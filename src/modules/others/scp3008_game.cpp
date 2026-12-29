#include "scp3008_game.h"
#include "core/display.h"
#include "core/mykeyboard.h"
#include "modules/others/audio.h"
#include <SD.h>
#include <globals.h>

#define C_BLACK      0x0000
#define C_WHITE      0xFFFF
#define C_RED        0xF800
#define C_DARKRED    0x6000
#define C_GREEN      0x07E0
#define C_DARKGREEN  0x03E0
#define C_BLUE       0x001F
#define C_CYAN       0x07FF
#define C_IKEA_BLUE  0x0295
#define C_IKEA_YEL   0xFFE0
#define C_ORANGE     0xFD20
#define C_PURPLE     0x780F
#define C_BROWN      0x8200
#define C_WOOD       0xA340
#define C_GRAY       0x4208
#define C_LIGHTGRAY  0x9CD3
#define C_SKIN       0xFE79

#define MAP_W 960
#define MAP_H 720
#define PLOT_SIZE 240
#define MAX_PROPS   96
#define MAX_SUPS    28
#define MAX_STAFF   10

enum State3008 { ST_START, ST_PLAY, ST_OVER };
// kind: 0=Ban go, 1=Sofa do, 2=Giuong xanh, 3=Ke sach, 4=Giuong vang, 5=Tu tim/xanh,
//       6=Cot tru co dinh, 7=Ghe banh cam, 8=Chau cay, 9=Thung go sieu ben, 10=Den dung phat sang, 11=Tivi
struct Prop { float x, y; int w, h, kind, hp, maxHp; bool active; };
struct Supply { float x, y; int kind; bool active; };
struct Staff { float x, y; bool active; };

static TFT_eSPI sprHost = TFT_eSPI();
static TFT_eSprite spr = TFT_eSprite(&sprHost);
static bool sprReady = false;

static State3008 gState = ST_START;
static float px, py, stamina = 100.0f;
static int hp = 100, hunger = 100, dayNum = 1;
static int hoverIdx = -1, carriedIdx = -1;
static float holdAngle = 270.0f;
static int lastQuarter = 3;
static bool sprintMode = false;
static bool rotateMode = false;
static int escHoldProgress = 0; // 0 -> 100% khi giữ ESC 3 giây

static int cycleTick = 0;
static const int HALF_DAY = 1600;
static bool isNight = false, isBloodNight = false;
static String curBgm = "";
static int plotThemes[12];

static Prop props[MAX_PROPS];
static Supply sups[MAX_SUPS];
static Staff staffs[MAX_STAFF];

static bool isLeftHeld() {
    if (check(PrevPress)) return true;
    #if defined(PREV_BTN)
    if (PREV_BTN >= 0 && digitalRead(PREV_BTN) == LOW) return true;
    #endif
    return (digitalRead(39) == LOW);
}

static bool isRightHeld() {
    if (check(NextPress)) return true;
    #if defined(NEXT_BTN)
    if (NEXT_BTN >= 0 && digitalRead(NEXT_BTN) == LOW) return true;
    #endif
    return (digitalRead(38) == LOW);
}
static bool isUpHeld() {
    if (check(UpPress)) return true;
    #if defined(UP_BTN)
    if (UP_BTN >= 0 && digitalRead(UP_BTN) == LOW) return true;
    #endif
    return (digitalRead(41) == LOW);
}

static bool isDownHeld() {
    if (check(DownPress)) return true;
    #if defined(DOWN_BTN)
    if (DOWN_BTN >= 0 && digitalRead(DOWN_BTN) == LOW) return true;
    #endif
    return (digitalRead(40) == LOW);
}

static bool isEscHeldPhysical() {
    #if defined(ESC_BTN)
    if (ESC_BTN > 0 && digitalRead(ESC_BTN) == LOW) return true;
    #endif
    #if defined(BACK_BTN)
    if (BACK_BTN > 0 && digitalRead(BACK_BTN) == LOW) return true;
    #endif
    return false;
}

static void sfx3008(const char *name, unsigned int freq, unsigned long dur) {
    if (!bruceConfig.soundEnabled) return;
    String mp3 = "/3008_sfx/" + String(name) + ".mp3";
    String wav = "/3008_sfx/" + String(name) + ".wav";
    if (SD.exists(mp3)) { stopAudioPlayback(); playAudioFile(&SD, mp3, PLAYBACK_ASYNC); curBgm = ""; return; }
    if (SD.exists(wav)) { stopAudioPlayback(); playAudioFile(&SD, wav, PLAYBACK_ASYNC); curBgm = ""; return; }
    if (freq > 0) _tone(freq, dur, PLAYBACK_ASYNC);
}

static void bgm3008() {
    if (!bruceConfig.soundEnabled) return;
    String target = !isNight ? "bgm_day" : (isBloodNight ? "blood_night" : "bgm_night");
    if (curBgm != target) {
        String mp3 = "/3008_sfx/" + target + ".mp3";
        String wav = "/3008_sfx/" + target + ".wav";
        if (SD.exists(mp3)) { stopAudioPlayback(); playAudioFile(&SD, mp3, PLAYBACK_ASYNC); curBgm = target; }
        else if (SD.exists(wav)) { stopAudioPlayback(); playAudioFile(&SD, wav, PLAYBACK_ASYNC); curBgm = target; }
    }
}

static bool boxHit(float x1, float y1, int w1, int h1, float x2, float y2, int w2, int h2) {
    return (x1 < x2 + w2 && x1 + w1 > x2 && y1 < y2 + h2 && y1 + h1 > y2);
}

static void spawnSupply(int i) {
    sups[i].x = random(30, MAP_W - 30);
    sups[i].y = random(30, MAP_H - 30);
    int r = random(100);
    sups[i].kind = (r < 35) ? 0 : (r < 80 ? 1 : 2);
    sups[i].active = true;
}

static void resetWorld3008() {
    gState = ST_PLAY;
    px = MAP_W / 2 + 20; py = MAP_H / 2 + 20;
    hp = 100; hunger = 100; stamina = 100.0f; dayNum = 1;
    hoverIdx = -1; carriedIdx = -1; holdAngle = 270.0f; lastQuarter = 3;
    sprintMode = false; rotateMode = false; escHoldProgress = 0;
    cycleTick = 0; isNight = false; isBloodNight = false; curBgm = "";

    int pIdx = 0;
    // 1. Cột trụ siêu thị đặt đúng giao điểm các khu vực
    for (int gx = 0; gx <= MAP_W; gx += PLOT_SIZE) {
        for (int gy = 0; gy <= MAP_H; gy += PLOT_SIZE) {
            if (pIdx < MAX_PROPS) props[pIdx++] = {(float)gx - 12, (float)gy - 12, 24, 24, 6, 9999, 9999, true};
        }
    }

    // 2. Quy hoạch 12 khu vực (4x3) theo chủ đề cố định, xếp ngay ngắn thẳng hàng
    const int fixedLayout[12] = {
        0, 3, 1, 4,   // Hàng trên: Khu Giường | Phòng Khách | Nhà Ăn | Kho Hàng
        3, 0, 2, 1,   // Hàng giữa: Phòng Khách | Khu Giường | Thư Viện | Nhà Ăn
        4, 2, 0, 3    // Hàng dưới: Kho Hàng | Thư Viện | Khu Giường | Phòng Khách
    };

    for (int pyIdx = 0; pyIdx < 3; pyIdx++) {
        for (int pxIdx = 0; pxIdx < 4; pxIdx++) {
            int cell = pyIdx * 4 + pxIdx;
            int theme = fixedLayout[cell];
            plotThemes[cell] = theme;
            int bx = pxIdx * PLOT_SIZE + 16; // Mép trái khu vực (rộng 208px)
            int by = pyIdx * PLOT_SIZE + 16; // Mép trên khu vực (cao 208px)

            // Hàm lambda nhỏ để đặt món đồ thẳng hàng vào khu vực
            auto addNeatProp = [&](int relX, int relY, int w, int h, int kind, int itemHp) {
                if (pIdx >= MAX_PROPS) return;
                float fx = bx + relX;
                float fy = by + relY;
                // Tránh đè ngay vị trí xuất phát của người chơi ở giữa bản đồ
                if (abs(fx - px) < 28 && abs(fy - py) < 28) return;
                props[pIdx++] = {fx, fy, w, h, kind, itemHp, itemHp, true};
            };

            if (theme == 0) {
                // KHU GIƯỜNG NGỦ: 2 hàng giường song song ngay ngắn + Đèn phát sáng ở giữa
                addNeatProp(24,  28, 28, 16, 2, 100); // Giường xanh 1
                addNeatProp(90,  28, 28, 16, 4, 100); // Giường vàng 1
                addNeatProp(156, 28, 28, 16, 2, 100); // Giường xanh 2
                addNeatProp(98,  98, 12, 12, 10, 100); // Đèn đứng trung tâm
                addNeatProp(24,  156, 28, 16, 4, 100); // Giường vàng 2
                addNeatProp(90,  156, 28, 16, 2, 100); // Giường xanh 3
                addNeatProp(156, 156, 28, 16, 4, 100); // Giường vàng 3
            } else if (theme == 1) {
                // KHU NHÀ ĂN (CAFETERIA): 4 bàn gỗ thẳng hàng 2x2 + 2 chậu cây trang trí
                addNeatProp(40,  40, 26, 16, 0, 100); // Bàn gỗ 1
                addNeatProp(136, 40, 26, 16, 0, 100); // Bàn gỗ 2
                addNeatProp(96,  96, 14, 14, 8, 100); // Chậu cây giữa
                addNeatProp(40,  148, 26, 16, 0, 100); // Bàn gỗ 3
                addNeatProp(136, 148, 26, 16, 0, 100); // Bàn gỗ 4
            } else if (theme == 2) {
                // KHU THƯ VIỆN & TỦ: 2 dãy kệ sách & tủ quần áo xếp thẳng tắp
                addNeatProp(24,  34, 34, 12, 3, 100); // Kệ sách 1
                addNeatProp(86,  34, 34, 12, 5, 100); // Tủ quần áo 1
                addNeatProp(148, 34, 34, 12, 3, 100); // Kệ sách 2
                addNeatProp(24,  154, 34, 12, 5, 100); // Tủ quần áo 2
                addNeatProp(86,  154, 34, 12, 3, 100); // Kệ sách 3
                addNeatProp(148, 154, 34, 12, 5, 100); // Tủ quần áo 4
            } else if (theme == 3) {
                // KHU PHÒNG KHÁCH: Bộ Sofa đỏ + 2 ghế bành cam hướng về Tivi + Đèn & Cây góc
                addNeatProp(84,  28, 36, 14, 1, 100); // Sofa đỏ chính
                addNeatProp(48,  64, 16, 16, 7, 100); // Ghế bành trái
                addNeatProp(140, 64, 16, 16, 7, 100); // Ghế bành phải
                addNeatProp(92,  140, 20, 14, 11, 100); // Tivi cổ điển đối diện
                addNeatProp(24,  160, 14, 14, 8, 100); // Chậu cây góc trái
                addNeatProp(168, 160, 12, 12, 10, 100); // Đèn đứng góc phải
            } else {
                // KHU KHO HÀNG: Xếp 6 thùng gỗ siêu bền ngay ngắn thành 2 hàng
                addNeatProp(32,  42, 20, 20, 9, 220);
                addNeatProp(94,  42, 20, 20, 9, 220);
                addNeatProp(156, 42, 20, 20, 9, 220);
                addNeatProp(32,  142, 20, 20, 9, 220);
                addNeatProp(94,  142, 20, 20, 9, 220);
                addNeatProp(156, 142, 20, 20, 9, 220);
            }
        }
    }
    while (pIdx < MAX_PROPS) props[pIdx++].active = false;

    for (int i = 0; i < MAX_SUPS; i++) spawnSupply(i);
    for (int i = 0; i < MAX_STAFF; i++) staffs[i] = {(float)random(40, MAP_W - 40), (float)random(40, MAP_H - 40), (i < 5)};
}

static void drawPropSpr(const Prop &p, int sx, int sy, bool highlight) {
    if (p.kind == 0) { spr.fillRect(sx, sy, p.w, p.h, C_WOOD); spr.drawRect(sx, sy, p.w, p.h, C_BROWN); }
    else if (p.kind == 1) { spr.fillRect(sx, sy, p.w, p.h, C_RED); spr.fillRect(sx, sy, p.w, 4, C_DARKRED); }
    else if (p.kind == 2) { spr.fillRect(sx, sy, p.w, p.h, C_IKEA_BLUE); spr.fillRect(sx + 2, sy + 2, 6, p.h - 4, C_WHITE); }
    else if (p.kind == 3) { spr.fillRect(sx, sy, p.w, p.h, C_BROWN); spr.drawFastHLine(sx + 1, sy + p.h / 2, p.w - 2, C_IKEA_YEL); }
    else if (p.kind == 4) { spr.fillRect(sx, sy, p.w, p.h, C_ORANGE); spr.fillRect(sx + 2, sy + 2, 6, p.h - 4, C_WHITE); }
    else if (p.kind == 5) { spr.fillRect(sx, sy, p.w, p.h, C_PURPLE); spr.drawRect(sx, sy, p.w, p.h, C_GREEN); }
    else if (p.kind == 6) { spr.fillRect(sx, sy, p.w, p.h, C_LIGHTGRAY); spr.drawRect(sx, sy, p.w, p.h, C_IKEA_BLUE); }
    else if (p.kind == 7) { spr.fillRect(sx, sy, p.w, p.h, C_ORANGE); spr.drawRect(sx, sy, p.w, p.h, C_RED); }
    else if (p.kind == 8) { spr.fillRect(sx + 2, sy + 2, p.w - 4, p.h - 4, C_BROWN); spr.fillCircle(sx + p.w / 2, sy + p.h / 2, p.w / 2 - 1, C_GREEN); }
    else if (p.kind == 9) { spr.fillRect(sx, sy, p.w, p.h, C_WOOD); spr.drawRect(sx, sy, p.w, p.h, C_IKEA_YEL); spr.drawLine(sx, sy, sx + p.w - 1, sy + p.h - 1, C_BROWN); }
    else if (p.kind == 10) { spr.fillCircle(sx + p.w / 2, sy + p.h / 2, p.w / 2, C_IKEA_YEL); spr.drawCircle(sx + p.w / 2, sy + p.h / 2, p.w / 2, C_WHITE); }
    else if (p.kind == 11) { spr.fillRect(sx, sy, p.w, p.h, C_GRAY); spr.fillRect(sx + 2, sy + 2, p.w - 6, p.h - 4, C_CYAN); }

    if (highlight) { spr.drawRect(sx - 2, sy - 2, p.w + 4, p.h + 4, C_WHITE); spr.drawRect(sx - 1, sy - 1, p.w + 2, p.h + 2, C_IKEA_YEL); }
}

static void render3008() {
    int viewH = tftHeight - 24;
    int camX = constrain((int)px - tftWidth / 2, 0, MAP_W - tftWidth);
    int camY = constrain((int)py - viewH / 2, 0, MAP_H - viewH);
    int psx = (int)px - camX, psy = (int)py - camY + 14;

    spr.fillSprite(isNight ? C_BLACK : 0x3186);
    for (int pyIdx = 0; pyIdx < 3; pyIdx++) {
        for (int pxIdx = 0; pxIdx < 4; pxIdx++) {
            int sx = pxIdx * PLOT_SIZE + 16 - camX, sy = pyIdx * PLOT_SIZE + 16 - camY + 14;
            int pw = PLOT_SIZE - 32, ph = PLOT_SIZE - 32;
            if (sx + pw < 0 || sx > tftWidth || sy + ph < 14 || sy > tftHeight - 10) continue;
            int th = plotThemes[pyIdx * 4 + pxIdx];
            uint16_t pCol = (th == 0) ? 0x014B : (th == 1) ? 0x4A49 : (th == 2) ? 0x2184 : (th == 3) ? 0x4140 : 0x2945;
            if (isNight) pCol = isBloodNight ? 0x1800 : 0x0841;
            spr.fillRect(sx, sy, pw, ph, pCol);
            spr.drawRect(sx, sy, pw, ph, isNight ? 0x2104 : C_LIGHTGRAY);
            if (th == 2 && !isNight) spr.fillRect(sx + pw / 2, sy + 1, pw / 2 - 1, ph - 2, 0x3008);

            // In tên khu vực ngay trên mặt sàn để dễ định hướng
            if (!isNight) {
                const char* zoneName = (th == 0) ? "KHU GIUONG" :
                                       (th == 1) ? "KHU NHA AN" :
                                       (th == 2) ? "THU VIEN & TU" :
                                       (th == 3) ? "PHONG KHACH" : "KHO HANG";
                spr.setTextSize(1);
                spr.setTextColor(C_LIGHTGRAY, pCol);
                spr.setCursor(sx + 6, sy + 6);
                spr.print(zoneName);
            }
        }
    }


    if (isNight) {
        // Vòng sáng đèn pin quanh người chơi
        spr.fillCircle(psx + 4, psy + 5, 62, isBloodNight ? 0x3800 : 0x2942);
        spr.fillCircle(psx + 4, psy + 5, 36, isBloodNight ? 0x5000 : 0x4204);
        spr.drawCircle(psx + 4, psy + 5, 62, isBloodNight ? C_RED : C_IKEA_YEL);
        // Các cây đèn đứng (kind == 10) cũng tự phát sáng ban đêm!
        for (int i = 0; i < MAX_PROPS; i++) {
            if (props[i].active && props[i].kind == 10 && i != carriedIdx) {
                int lx = (int)props[i].x - camX + 5, ly = (int)props[i].y - camY + 19;
                if (lx > -45 && lx < tftWidth + 45 && ly > -30 && ly < tftHeight + 30) {
                    spr.fillCircle(lx, ly, 42, 0x2942);
                }
            }
        }
    }

    for (int i = 0; i < MAX_SUPS; i++) {
        if (!sups[i].active) continue;
        int sx = (int)sups[i].x - camX, sy = (int)sups[i].y - camY + 14;
        if (sx < -10 || sx > tftWidth || sy < 10 || sy > tftHeight - 10) continue;
        if (sups[i].kind == 0) { spr.fillRect(sx, sy, 9, 7, C_WHITE); spr.fillRect(sx + 4, sy + 1, 2, 5, C_RED); spr.fillRect(sx + 2, sy + 3, 5, 2, C_RED); }
        else if (sups[i].kind == 1) spr.fillCircle(sx + 4, sy + 4, 4, C_ORANGE);
        else spr.fillRect(sx + 1, sy, 5, 7, C_CYAN);
    }

    for (int i = 0; i < MAX_PROPS; i++) {
        if (!props[i].active || i == carriedIdx) continue;
        int sx = (int)props[i].x - camX, sy = (int)props[i].y - camY + 14;
        if (sx + props[i].w < -4 || sx > tftWidth + 4 || sy + props[i].h < 10 || sy > tftHeight - 6) continue;
        drawPropSpr(props[i], sx, sy, (i == hoverIdx));
    }

    for (int i = 0; i < MAX_STAFF; i++) {
        if (!staffs[i].active) continue;
        int sx = (int)staffs[i].x - camX, sy = (int)staffs[i].y - camY + 14;
        if (sx < -12 || sx > tftWidth || sy < 10 || sy > tftHeight - 10) continue;
        spr.fillRect(sx + 2, sy, 6, 4, C_WHITE);
        spr.fillRect(sx + 1, sy + 4, 8, 2, C_IKEA_YEL);
        spr.fillRect(sx + 1, sy + 6, 8, 2, C_IKEA_BLUE);
        spr.fillRect(sx + 1, sy + 8, 2, 5, C_GRAY);
        spr.fillRect(sx + 7, sy + 8, 2, 5, C_GRAY);
        if (isNight) spr.drawPixel(sx + 4, sy + 1, C_RED);
    }

    spr.fillRect(psx + 2, psy, 5, 4, C_SKIN);
    spr.fillRect(psx + 1, psy + 4, 7, 4, sprintMode ? C_CYAN : C_ORANGE);
    spr.fillRect(psx + 1, psy + 8, 2, 3, C_BLUE);
    spr.fillRect(psx + 6, psy + 8, 2, 3, C_BLUE);

    if (carriedIdx != -1) {
        float rad = holdAngle * 3.14159f / 180.0f;
        float radius = 16.0f + max(props[carriedIdx].w, props[carriedIdx].h) / 2.0f;
        int placeX = (int)(psx + 4 + cos(rad) * radius - props[carriedIdx].w / 2.0f);
        int placeY = (int)(psy + 5 + sin(rad) * radius - props[carriedIdx].h / 2.0f);
        drawPropSpr(props[carriedIdx], placeX, placeY, true);
    }

    uint16_t hudCol = isBloodNight ? C_DARKRED : C_IKEA_BLUE;
    spr.fillRect(0, 0, tftWidth, 14, hudCol);
    spr.setTextSize(1); spr.setTextColor(C_IKEA_YEL, hudCol);
    spr.setCursor(3, 3); spr.printf("N%d %s", dayNum, !isNight ? "NGAY" : (isBloodNight ? "DEM DO" : "DEM"));
    spr.setTextColor(C_WHITE, hudCol);
    spr.setCursor(66, 3); spr.printf("HP:%d", hp);
    spr.setCursor(110, 3); spr.printf("NO:%d", hunger);
    spr.setTextColor(sprintMode ? C_CYAN : C_GREEN, hudCol);
    spr.setCursor(tftWidth - 48, 3); spr.printf("CHAY:%d", (int)stamina);

    // Hiển thị thanh tiến trình thoát game khi ấn giữ ESC 3 giây
    if (escHoldProgress > 0) {
        int barW = tftWidth - 40;
        spr.fillRect(18, 22, barW + 4, 18, C_BLACK);
        spr.drawRect(18, 22, barW + 4, 18, C_RED);
        spr.fillRect(20, 24, (barW * escHoldProgress) / 100, 14, C_RED);
        spr.setTextColor(C_WHITE);
        spr.setCursor(28, 27);
        spr.printf("GIU ESC 3s DE THOAT (%d%%)", escHoldProgress);
    }

    spr.fillRect(0, tftHeight - 10, tftWidth, 10, C_BLACK);
    spr.setTextColor(rotateMode ? C_IKEA_YEL : C_LIGHTGRAY, C_BLACK); spr.setCursor(4, tftHeight - 9);
    if (carriedIdx != -1) spr.print(rotateMode ? "[XOAY DO] TRAI/PHAI:Xoay | ESC:Di chuyen" : "ESC(1 lan):Xoay do | OK:Dat xuong");
    else if (hoverIdx != -1) spr.print("Nhan OK de CAM mon do nay len!");
    else spr.print(sprintMode ? "DANG CHAY NHANH (OK de tat)" : "OK:Chay nhanh | Giu ESC 3s:Thoat");

    tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer());
}
void scp3008_setup() {
    if (!sprReady) { spr.setColorDepth(16); spr.createSprite(tftWidth, tftHeight); sprReady = true; }
    gState = ST_START;
    spr.fillSprite(C_IKEA_BLUE);
    spr.fillRect(10, 8, tftWidth - 20, 22, C_IKEA_YEL);
    spr.setTextSize(2); spr.setTextColor(C_IKEA_BLUE, C_IKEA_YEL);
    spr.setCursor(tftWidth / 2 - 48, 11); spr.print("SCP-3008");
    spr.setTextSize(1); spr.setTextColor(C_WHITE, C_IKEA_BLUE);
    spr.setCursor(10, 38); spr.print("- Den gan do vat (vien sang) -> OK: Cam");
    spr.setCursor(10, 50); spr.print("- Bam 1 lan ESC: Bat/Tat Xoay do");
    spr.setCursor(10, 62); spr.print("- Tay khong + OK: Bat/Tat Chay nhanh");
    spr.setCursor(10, 74); spr.print("- An giu ESC 3 giay de thoat game");
    spr.setTextColor(C_IKEA_YEL, C_IKEA_BLUE);
    spr.setCursor(28, tftHeight - 16); spr.print("An OK de vao sieu thi");
    tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer());
    scp3008_loop();
}

void scp3008_loop() {
    static unsigned long escPressStart = 0;
    static unsigned long lastEscSeen = 0;
    static bool escHolding = false;

    while (true) {
        unsigned long now = millis();
        bool escEvent = check(EscPress);
        bool escPin = isEscHeldPhysical();

        if (escEvent || escPin) {
            if (!escHolding) {
                escHolding = true;
                escPressStart = now;
            }
            lastEscSeen = now;
        }

        if (escHolding) {
            bool released = (!escPin && (now - lastEscSeen > 260));
            if (released) {
                if (gState == ST_PLAY && carriedIdx != -1) {
                    rotateMode = !rotateMode;
                    sfx3008("pickup", rotateMode ? 1350 : 900, 30);
                }
                escHolding = false;
                escHoldProgress = 0;
            } else {
                unsigned long heldMs = now - escPressStart;
                escHoldProgress = min(100, (int)((heldMs * 100) / 3000));
                if (heldMs >= 3000) {
                    escHolding = false;
                    escHoldProgress = 0;
                    stopAudioPlayback();
                    returnToMenu = true;
                    break;
                }
            }
        }

        if (gState == ST_START) {
            if (check(SelPress)) { sfx3008("pickup", 950, 40); resetWorld3008(); }
            else if (escHoldProgress > 0) {
                int barW = tftWidth - 40;
                spr.fillRect(18, 22, barW + 4, 18, C_BLACK);
                spr.drawRect(18, 22, barW + 4, 18, C_RED);
                spr.fillRect(20, 24, (barW * escHoldProgress) / 100, 14, C_RED);
                spr.setTextColor(C_WHITE); spr.setCursor(28, 27);
                spr.printf("GIU ESC 3s DE THOAT (%d%%)", escHoldProgress);
                tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer());
            }
        } else if (gState == ST_PLAY) {
            bgm3008();

            if (++cycleTick >= HALF_DAY) {
                cycleTick = 0; isNight = !isNight;
                if (isNight) {
                    isBloodNight = (dayNum % 3 == 0);
                    sfx3008(isBloodNight ? "blood_night" : "night_alarm", 260, 160);
                    int activeStaff = min(MAX_STAFF, 4 + dayNum);
                    for (int i = 0; i < activeStaff; i++) if (!staffs[i].active) {
                        staffs[i] = {(float)random(30, MAP_W - 30), (float)random(30, MAP_H - 30), true};
                    }
                } else {
                    dayNum++; isBloodNight = false;
                    for (int i = 0; i < MAX_SUPS; i++) if (!sups[i].active) spawnSupply(i);
                }
            }
            if (cycleTick % 160 == 0) { if (hunger > 0) hunger--; else hp -= 2; }
            if (check(SelPress)) {
                if (carriedIdx != -1) {
                    float rad = holdAngle * 3.14159f / 180.0f;
                    float radius = 16.0f + max(props[carriedIdx].w, props[carriedIdx].h) / 2.0f;
                    float wx = px + 4 + cos(rad) * radius - props[carriedIdx].w / 2.0f;
                    float wy = py + 5 + sin(rad) * radius - props[carriedIdx].h / 2.0f;
                    props[carriedIdx].x = constrain(wx, 8, MAP_W - props[carriedIdx].w - 8);
                    props[carriedIdx].y = constrain(wy, 8, MAP_H - props[carriedIdx].h - 8);
                    carriedIdx = -1; rotateMode = false;
                    sfx3008("place", 700, 50);
                } else if (hoverIdx != -1) {
                    carriedIdx = hoverIdx; hoverIdx = -1;
                    holdAngle = 270.0f; lastQuarter = 3;
                    sprintMode = false; rotateMode = false;
                    sfx3008("pickup", 1050, 35);
                } else {
                    sprintMode = !sprintMode;
                    sfx3008("pickup", sprintMode ? 1400 : 800, 25);
                }
            }

            bool upNow = isUpHeld(), downNow = isDownHeld();
            bool leftNow = isLeftHeld(), rightNow = isRightHeld();

            if (carriedIdx != -1 && rotateMode) {
                int dir = leftNow ? -1 : (rightNow ? 1 : 0);
                if (dir != 0) {
                    holdAngle += dir * 3.5f;
                    if (holdAngle >= 360.0f) holdAngle -= 360.0f;
                    if (holdAngle < 0.0f) holdAngle += 360.0f;
                    int q = ((int)(holdAngle + 45.0f) / 90) % 4;
                    if (q != lastQuarter) {
                        lastQuarter = q;
                        int tmp = props[carriedIdx].w; props[carriedIdx].w = props[carriedIdx].h; props[carriedIdx].h = tmp;
                        sfx3008("pickup", 1250, 15);
                    }
                }
            } else {
                bool moving = false;
                float spd = (sprintMode && carriedIdx == -1 && stamina > 2.0f) ? 5.8f : 2.6f;
                if (sprintMode && stamina <= 2.0f) sprintMode = false;

                float nx = px, ny = py;
                if (upNow)    { ny -= spd; moving = true; }
                if (downNow)  { ny += spd; moving = true; }
                if (leftNow)  { nx -= spd; moving = true; }
                if (rightNow) { nx += spd; moving = true; }

                if (sprintMode && moving) stamina = max(0.0f, stamina - 0.85f);
                else stamina = min(100.0f, stamina + 0.55f);

                nx = constrain(nx, 6, MAP_W - 14);
                ny = constrain(ny, 6, MAP_H - 16);

                bool blocked = false;
                for (int i = 0; i < MAX_PROPS; i++) {
                    if (props[i].active && i != carriedIdx && boxHit(nx, ny, 9, 11, props[i].x, props[i].y, props[i].w, props[i].h)) { blocked = true; break; }
                }
                if (!blocked) { px = nx; py = ny; }
            }

            hoverIdx = -1;
            if (carriedIdx == -1) {
                float bestDist = 32.0f;
                for (int i = 0; i < MAX_PROPS; i++) {
                    if (!props[i].active || props[i].kind == 6) continue;
                    float cx = props[i].x + props[i].w / 2.0f, cy = props[i].y + props[i].h / 2.0f;
                    float d = sqrt((px - cx) * (px - cx) + (py - cy) * (py - cy));
                    if (d < bestDist) { bestDist = d; hoverIdx = i; }
                }
            }

            for (int i = 0; i < MAX_SUPS; i++) {
                if (!sups[i].active) continue;
                if (boxHit(px, py, 9, 11, sups[i].x, sups[i].y, 9, 7)) {
                    if (sups[i].kind == 0) { hp = min(100, hp + 40); sfx3008("medkit", 1400, 50); }
                    else if (sups[i].kind == 1) { hunger = min(100, hunger + 30); hp = min(100, hp + 10); sfx3008("eat", 1200, 40); }
                    else { stamina = 100.0f; hunger = min(100, hunger + 15); sfx3008("eat", 1300, 30); }
                    sups[i].active = false;
                }
            }

            float eSpd = !isNight ? 0.8f : (isBloodNight ? 3.8f : 3.0f);
            for (int i = 0; i < MAX_STAFF; i++) {
                if (!staffs[i].active) continue;
                float dx = px - staffs[i].x, dy = py - staffs[i].y, dist = sqrt(dx * dx + dy * dy);
                if (!isNight) {
                    staffs[i].x = constrain(staffs[i].x + cos(cycleTick * 0.025f + i) * eSpd, 12, MAP_W - 22);
                    staffs[i].y = constrain(staffs[i].y + sin(cycleTick * 0.025f + i) * eSpd, 12, MAP_H - 22);
                } else if (dist > 1.0f) {
                    float ex = staffs[i].x + (dx / dist) * eSpd, ey = staffs[i].y + (dy / dist) * eSpd;
                    bool hitProp = false;
                    for (int f = 0; f < MAX_PROPS; f++) {
                        if (props[f].active && f != carriedIdx && boxHit(ex, ey, 10, 13, props[f].x, props[f].y, props[f].w, props[f].h)) {
                            hitProp = true;
                            if (props[f].kind != 6 && --props[f].hp <= 0) { props[f].active = false; sfx3008("hurt", 160, 70); }
                            break;
                        }
                    }
                    if (!hitProp) { staffs[i].x = ex; staffs[i].y = ey; }
                    if (dist < 11.0f && cycleTick % 18 == 0) { hp -= (isBloodNight ? 14 : 8); sfx3008("hurt", 220, 60); }
                }
            }

            if (hp <= 0) {
                hp = 0; gState = ST_OVER; sfx3008("gameover", 180, 350);
                spr.fillSprite(C_BLACK);
                spr.setTextSize(2); spr.setTextColor(C_RED, C_BLACK);
                spr.setCursor(tftWidth / 2 - 64, 34); spr.print("BAN DA HY SINH");
                spr.setTextSize(1); spr.setTextColor(C_WHITE, C_BLACK);
                spr.setCursor(tftWidth / 2 - 68, 64); spr.printf("Song sot: %d ngay dem", dayNum);
                spr.setTextColor(C_IKEA_YEL, C_BLACK);
                spr.setCursor(tftWidth / 2 - 54, 88); spr.print("An OK de choi lai");
                tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer());
                continue;
            }
            render3008();
        } else if (gState == ST_OVER) {
            if (check(SelPress)) { sfx3008("pickup", 950, 40); resetWorld3008(); }
        }
        vTaskDelay(pdMS_TO_TICKS(16));
    }
    delay(150);
}
