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

void onChatDataRecv(const uint8_t *mac, const uint8_t *data, int len) {
    if (len != sizeof(ChatPkt)) return;
    ChatPkt pkt;
    memcpy(&pkt, data, sizeof(pkt));
    if (pkt.kind == KIND_TYPING) {
        peerIsTyping = true;
        lastTypeTick = millis();
        dirtyChat = true;
    } else if (pkt.kind == KIND_TEXT) {
        peerIsTyping = false;
        msgList.push_back({false, String(pkt.body)});
        if (msgList.size() > 25) msgList.erase(msgList.begin());
        dirtyChat = true;
    }
}
