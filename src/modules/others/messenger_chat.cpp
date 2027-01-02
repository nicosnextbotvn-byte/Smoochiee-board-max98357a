#include "messenger_chat.h"
#include "core/display.h"
#include "core/mykeyboard.h"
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
    String text;
};

static std::vector<BubbleItem> msgList;
static bool peerIsTyping = false;
static unsigned long lastTypeTick = 0;
static bool dirtyChat = true;
static uint8_t targetMac[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

void onChatDataRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
    if (len != sizeof(ChatPkt)) return;
    ChatPkt pkt;
    memcpy(&pkt, data, sizeof(ChatPkt));
    if (pkt.kind == KIND_TYPING) {
        peerIsTyping = true;
        lastTypeTick = millis();
    } else if (pkt.kind == KIND_TEXT) {
        peerIsTyping = false;
        pkt.body[sizeof(pkt.body) - 1] = '\0';
        if (msgList.size() >= 20) msgList.erase(msgList.begin());
        msgList.push_back({false, String(pkt.body)});
    }
    dirtyChat = true;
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
        uint16_t col = msgList[i].isMe ? 0x04FF : 0x2945;
        tft.fillRoundRect(bX, curY, bW, 16, 6, col);
        tft.setTextColor(TFT_WHITE);
        tft.drawString(msgList[i].text, bX + 6, curY + 5);
        curY -= 4;
    }

    tft.fillRect(0, inputY, splitX - 1, tftHeight - inputY, 0x18E3);
    tft.drawRect(2, inputY + 2, splitX - 5, tftHeight - inputY - 4, TFT_CYAN);
    tft.setTextColor(TFT_WHITE);
    tft.drawString(draft + "|", 6, inputY + 7);
}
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
                    ChatPkt pkt = {KIND_TEXT, ""};
                    draft.toCharArray(pkt.body, sizeof(pkt.body));
                    esp_now_send(targetMac, (uint8_t *)&pkt, sizeof(pkt));
                    msgList.push_back({true, draft});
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

