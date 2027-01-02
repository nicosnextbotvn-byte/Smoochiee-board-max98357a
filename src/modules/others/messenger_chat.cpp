#include "messenger_chat.h"
#include "core/display.h"
#include "core/mykeyboard.h"
#include "core/connect/esp_connection.h"
#include <esp_now.h>
#include <WiFi.h>
#include <vector>

enum MsgKind : uint8_t { KIND_TEXT = 1, KIND_TYPING = 2 };

struct ChatPkt {
    uint8_t kind;
    char body[96];
};

struct BubbleItem {
    bool isMe;
    bool isLegacy;
    String text;
};

static std::vector<BubbleItem> msgList;
static bool peerIsTyping = false;
static unsigned long lastTypeTick = 0;
static bool dirtyChat = true;
static uint8_t targetMac[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

void onChatDataRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
    if (!info || !data) return;
    if (len == sizeof(ChatPkt)) {
        ChatPkt pkt;
        memcpy(&pkt, data, sizeof(ChatPkt));
        if (pkt.kind == KIND_TYPING) {
            peerIsTyping = true;
            lastTypeTick = millis();
        } else if (pkt.kind == KIND_TEXT) {
            peerIsTyping = false;
            pkt.body[sizeof(pkt.body) - 1] = '\0';
            if (msgList.size() >= 20) msgList.erase(msgList.begin());
            msgList.push_back({false, false, String(pkt.body)}); // Bản mới -> Xanh nước biển
        }
        dirtyChat = true;
    } else if (len == sizeof(EspConnection::Message)) {
        EspConnection::Message msg;
        memcpy(&msg, data, sizeof(msg));
        if (msg.ping) {
            EspConnection::Message pong;
            pong.pong = true;
            esp_now_peer_info_t p = {};
            memcpy(p.peer_addr, info->src_addr, 6);
            if (!esp_now_is_peer_exist(info->src_addr)) esp_now_add_peer(&p);
            esp_now_send(info->src_addr, (uint8_t *)&pong, sizeof(pong));
            return;
        }
        if (!msg.pong && !msg.isFile && msg.dataSize > 0) {
            size_t sz = std::min<size_t>(msg.dataSize, ESP_DATA_SIZE - 1);
            msg.data[sz] = '\0';
            if (msgList.size() >= 20) msgList.erase(msgList.begin());
            msgList.push_back({false, true, String((char *)msg.data)}); // Bản cũ -> Xám
            dirtyChat = true;
        }
    }
}

const char miniKb[8][4] = {
    {'A', 'B', 'C', 'D'}, {'E', 'F', 'G', 'H'},
    {'I', 'J', 'K', 'L'}, {'M', 'N', 'O', 'P'},
    {'Q', 'R', 'S', 'T'}, {'U', 'V', 'W', 'X'},
    {'Y', 'Z', '0', '1'}, {' ', '<', '?', '>'}
};

void drawChatLeft(int splitX, int inputY, const String &draft) {
    tft.fillRect(0, 0, splitX, tftHeight, TFT_BLACK);
    tft.drawFastVLine(splitX - 1, 0, tftHeight, TFT_DARKGREY);
    tft.setTextSize(1);

    int curY = inputY - 6;
    if (peerIsTyping) {
        curY -= 20;
        tft.fillRoundRect(4, curY, 44, 16, 6, 0x39E7);
        int dots = (millis() / 400) % 4;
        String dStr = "";
        for (int i = 0; i < dots; i++) dStr += ".";
        tft.setTextColor(TFT_WHITE);
        tft.drawString(dStr, 12, curY + 4);
        curY -= 4;
    }

    for (int i = (int)msgList.size() - 1; i >= 0 && curY > 4; i--) {
        int bW = min((int)msgList[i].text.length() * 6 + 12, splitX - 16);
        curY -= 18;
        int bX = msgList[i].isMe ? (splitX - bW - 6) : 4;
        uint16_t col = msgList[i].isMe ? 0x02B5 : (msgList[i].isLegacy ? 0x4A49 : 0x05BF);
        tft.fillRoundRect(bX, curY, bW, 16, 6, col);
        tft.setTextColor(msgList[i].isMe || msgList[i].isLegacy ? TFT_WHITE : TFT_BLACK);
        tft.drawString(msgList[i].text, bX + 6, curY + 5);
        curY -= 4;
    }

    tft.fillRect(0, inputY, splitX - 1, tftHeight - inputY, 0x18E3);
    tft.drawRect(2, inputY + 2, splitX - 5, tftHeight - inputY - 4, TFT_CYAN);
    tft.setTextColor(TFT_WHITE);
    tft.drawString(draft + "|", 6, inputY + 7);
}

void drawMiniKbRight(int splitX, int sR, int sC) {
    int cW = (tftWidth - splitX) / 4, cH = tftHeight / 8;
    tft.setTextSize(1);
    for (int r = 0; r < 8; r++) {
        for (int c = 0; c < 4; c++) {
            int x = splitX + c * cW, y = r * cH;
            bool sel = (r == sR && c == sC);
            uint16_t bg = sel ? TFT_GREEN : (miniKb[r][c] == '>' ? 0x04FF : 0x2104);
            tft.fillRect(x + 1, y + 1, cW - 2, cH - 2, bg);
            tft.setTextColor(sel ? TFT_BLACK : TFT_WHITE);
            char chStr[2] = { miniKb[r][c], '\0' };
            tft.drawString(chStr, x + cW / 2 - 3, y + cH / 2 - 4);
        }
    }
}


void messenger_setup() {
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    if (esp_now_init() != ESP_OK) return;
    esp_now_register_recv_cb(onChatDataRecv);
    esp_now_peer_info_t peer = {};
    memcpy(peer.peer_addr, targetMac, 6);
    esp_now_add_peer(&peer);

    int splitX = (tftWidth * 62) / 100, inputY = tftHeight - 24, r = 0, c = 0;
    String draft = "";
    unsigned long lastSentType = 0, lastAnim = 0;
    drawMiniKbRight(splitX, r, c);

    while (true) {
        if (peerIsTyping && millis() - lastTypeTick > 3000) { peerIsTyping = false; dirtyChat = true; }
        bool mv = false;
        if (check(UpPress))   { r = (r + 7) % 8; mv = true; }
        if (check(DownPress)) { r = (r + 1) % 8; mv = true; }
        if (check(PrevPress)) { c = (c + 3) % 4; mv = true; }
        if (check(NextPress)) { c = (c + 1) % 4; mv = true; }
        if (mv) drawMiniKbRight(splitX, r, c);

        if (check(SelPress)) {
            char k = miniKb[r][c];
            if (k == '<') { if (draft.length() > 0) draft.remove(draft.length() - 1); }
            else if (k == '>') {
                if (draft.length() > 0) {
                    // 1. Gửi chuẩn Messenger mới
                    ChatPkt pkt = {KIND_TEXT, ""};
                    draft.toCharArray(pkt.body, sizeof(pkt.body));
                    esp_now_send(targetMac, (uint8_t *)&pkt, sizeof(pkt));

                    // 2. Gửi kèm chuẩn Connect cũ cho máy Uchiha
                    EspConnection::Message oldMsg;
                    size_t cLen = std::min<size_t>(draft.length(), ESP_DATA_SIZE - 1);
                    oldMsg.dataSize = oldMsg.totalBytes = oldMsg.bytesSent = cLen;
                    oldMsg.done = true;
                    memcpy(oldMsg.data, draft.c_str(), cLen);
                    oldMsg.data[cLen] = '\0';
                    esp_now_send(targetMac, (uint8_t *)&oldMsg, sizeof(oldMsg));

                    if (msgList.size() >= 20) msgList.erase(msgList.begin());
                    msgList.push_back({true, false, draft});
                    draft = "";
                }
            } else {
                draft += k;
                if (millis() - lastSentType > 1500) {
                    ChatPkt t = {KIND_TYPING, ""};
                    esp_now_send(targetMac, (uint8_t *)&t, sizeof(t));
                    lastSentType = millis();
                }
            }
            dirtyChat = true;
        }
        if (dirtyChat || (peerIsTyping && millis() - lastAnim > 400)) {
            drawChatLeft(splitX, inputY, draft);
            dirtyChat = false;
            lastAnim = millis();
        }
        if (check(EscPress)) break;
        delay(10);
    }
    esp_now_deinit();
}

// Fallback đầy đủ cho toàn bộ hệ thống LED của Bruce Firmware
__attribute__((weak)) void beginLed() {}
__attribute__((weak)) void blinkLed() {}
__attribute__((weak)) void blinkLed(int count) {}
__attribute__((weak)) void ledSetup() {}
__attribute__((weak)) void setLedBrightness(int b) {}
__attribute__((weak)) void applyLedColor() {}
__attribute__((weak)) void setLedColorConfig() {}
__attribute__((weak)) void setLedEffectConfig() {}
__attribute__((weak)) void setLedBrightnessConfig() {}
__attribute__((weak)) void ledOff() {}
