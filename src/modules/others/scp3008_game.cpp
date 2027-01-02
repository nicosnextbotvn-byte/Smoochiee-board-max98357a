#include "scp3008_game.h"
#include "core/display.h"
#include "core/mykeyboard.h"
#include "modules/others/audio.h"
#include <SD.h>
#include <globals.h>
extern void __attribute__((weak)) playAudioFile(const String &filename, PlaybackMode mode);
extern void __attribute__((weak)) stopAudioPlayback();
#define playAudioFile(...) do { if (playAudioFile) playAudioFile(__VA_ARGS__); } while(0)
#define stopAudioPlayback() do { if (stopAudioPlayback) stopAudioPlayback(); } while(0)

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

#define MAP_W 816
#define MAP_H 544
#define PLOT_SIZE 136 // Thu gọn ô Plot vừa tầm nhìn màn hình Smoochiee (6x4 = 24 khu vực)
#define MAX_PROPS   140
#define MAX_SUPS    45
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
static int plotThemes[24];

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

// Sinh vật phẩm đúng chỗ: Medkit ở Khu Y Tế / Kệ, Đồ ăn ở Khu Nhà Ăn / Trên mặt bàn
static void spawnSupply(int i) {
    int medCandidates[40], medCount = 0;
    int foodCandidates[40], foodCount = 0;
    int otherCandidates[60], otherCount = 0;

    for (int p = 0; p < MAX_PROPS; p++) {
        if (!props[p].active) continue;
        int col = constrain((int)(props[p].x + props[p].w / 2) / PLOT_SIZE, 0, 5);
        int row = constrain((int)(props[p].y + props[p].h / 2) / PLOT_SIZE, 0, 3);
        int theme = plotThemes[row * 6 + col];

        // Kệ thuốc trong Khu Y Tế (theme == 5)
        if (theme == 5 && props[p].kind == 3 && medCount < 40) {
            medCandidates[medCount++] = p;
        }
        // Bàn trong Khu Nhà Ăn (theme == 1)
        else if (theme == 1 && props[p].kind == 0 && foodCount < 40) {
            foodCandidates[foodCount++] = p;
        }
        // Các bàn/kệ/tủ ở khu khác
        else if ((props[p].kind == 0 || props[p].kind == 3 || props[p].kind == 5) && otherCount < 60) {
            otherCandidates[otherCount++] = p;
        }
    }

    int pick = -1;
    // 15 vật phẩm đầu tiên chia đều vào Khu Y Tế và Nhà Ăn
    if (i < 8 && medCount > 0) {
        pick = medCandidates[i % medCount];
        sups[i].kind = 0; // 100% Hộp Y Tế (Medkit)
    } else if (i < 18 && foodCount > 0) {
        pick = foodCandidates[(i - 8) % foodCount];
        sups[i].kind = (i % 2 == 0) ? 1 : 2; // 50% Thịt viên, 50% Nước uống
    } else if (otherCount > 0) {
        pick = otherCandidates[random(otherCount)];
        sups[i].kind = random(3);
    }

    if (pick != -1) {
        sups[i].x = props[pick].x + props[pick].w / 2.0f - 4;
        sups[i].y = props[pick].y + props[pick].h / 2.0f - 3;
    } else {
        sups[i].x = random(30, MAP_W - 30);
        sups[i].y = random(30, MAP_H - 30);
        sups[i].kind = random(3);
    }
    sups[i].active = true;
}

static void resetWorld3008() {
    gState = ST_PLAY;
    px = MAP_W / 2 + 12; py = MAP_H / 2 + 12;
    hp = 100; hunger = 100; stamina = 100.0f; dayNum = 1;
    hoverIdx = -1; carriedIdx = -1; holdAngle = 270.0f; lastQuarter = 3;
    sprintMode = false; rotateMode = false; escHoldProgress = 0;
    cycleTick = 0; isNight = false; isBloodNight = false; curBgm = "";

    int pIdx = 0;
    // 1. Cột trụ siêu thị đánh dấu giao điểm các khu vực (6x4)
    for (int gx = 0; gx <= MAP_W; gx += PLOT_SIZE) {
        for (int gy = 0; gy <= MAP_H; gy += PLOT_SIZE) {
            if (pIdx < MAX_PROPS) props[pIdx++] = {(float)gx - 9, (float)gy - 9, 18, 18, 6, 9999, 9999, true};
        }
    }

    // 2. Quy hoạch 24 khu vực nhỏ gọn (6x4) chuẩn tỷ lệ Roblox 3008
    // 0:Khu Giường, 1:Nhà Ăn, 2:Thư Viện & Tủ, 3:Phòng Khách, 4:Kho Hàng, 5:Khu Y Tế (Medkits)
    const int fixedLayout[24] = {
        0, 3, 1, 5, 0, 4,
        1, 0, 2, 3, 1, 2,
        4, 5, 0, 1, 3, 0,
        2, 1, 4, 0, 5, 3
    };

    for (int pyIdx = 0; pyIdx < 4; pyIdx++) {
        for (int pxIdx = 0; pxIdx < 6; pxIdx++) {
            int cell = pyIdx * 6 + pxIdx;
            int theme = fixedLayout[cell];
            plotThemes[cell] = theme;
            int bx = pxIdx * PLOT_SIZE + 12; // Mép trái ô (rộng 112px)
            int by = pyIdx * PLOT_SIZE + 12; // Mép trên ô (cao 112px)

            auto addNeatProp = [&](int relX, int relY, int w, int h, int kind, int itemHp) {
                if (pIdx >= MAX_PROPS) return;
                float fx = bx + relX;
                float fy = by + relY;
                if (abs(fx - px) < 24 && abs(fy - py) < 24) return;
                props[pIdx++] = {fx, fy, w, h, kind, itemHp, itemHp, true};
            };

            if (theme == 0) {
                // KHU GIƯỜNG: 4 giường xếp gọn 2 hàng + 1 đèn đứng giữa
                addNeatProp(14, 18, 24, 14, 2, 100);
                addNeatProp(74, 18, 24, 14, 4, 100);
                addNeatProp(51, 51, 10, 10, 10, 100);
                addNeatProp(14, 82, 24, 14, 4, 100);
                addNeatProp(74, 82, 24, 14, 2, 100);
            } else if (theme == 1) {
                // KHU NHÀ ĂN: 3 bàn gỗ xếp thẳng hàng (nơi xuất hiện Thịt viên & Nước)
                addNeatProp(16, 22, 24, 14, 0, 100);
                addNeatProp(72, 22, 24, 14, 0, 100);
                addNeatProp(44, 76, 24, 14, 0, 100);
            } else if (theme == 2) {
                // THƯ VIỆN & TỦ: 2 dãy kệ sách & tủ
                addNeatProp(14, 20, 30, 10, 3, 100);
                addNeatProp(68, 20, 30, 10, 5, 100);
                addNeatProp(14, 84, 30, 10, 5, 100);
                addNeatProp(68, 84, 30, 10, 3, 100);
            } else if (theme == 3) {
                // PHÒNG KHÁCH: Sofa đỏ + Ghế bành + Tivi đối diện
                addNeatProp(40, 18, 32, 12, 1, 100);
                addNeatProp(16, 48, 14, 14, 7, 100);
                addNeatProp(82, 48, 14, 14, 7, 100);
                addNeatProp(48, 82, 16, 12, 11, 100);
            } else if (theme == 4) {
                // KHO HÀNG: 4 thùng gỗ siêu bền xếp vuông vức
                addNeatProp(22, 24, 18, 18, 9, 220);
                addNeatProp(72, 24, 18, 18, 9, 220);
                addNeatProp(22, 72, 18, 18, 9, 220);
                addNeatProp(72, 72, 18, 18, 9, 220);
            } else {
                // KHU Y TẾ (MEDKITS PLOT): 2 kệ thuốc trắng + chậu cây (chuyên ra Medkit)
                addNeatProp(18, 26, 28, 12, 3, 100);
                addNeatProp(66, 26, 28, 12, 3, 100);
                addNeatProp(50, 76, 12, 12, 8, 100);
            }
        }
    }
    while (pIdx < MAX_PROPS) props[pIdx++].active = false;

    for (int i = 0; i < MAX_SUPS; i++) spawnSupply(i);
    for (int i = 0; i < MAX_STAFF; i++) staffs[i] = {(float)random(30, MAP_W - 30), (float)random(30, MAP_H - 30), (i < 5)};
}


static void drawPropSpr(const Prop &p, int sx, int sy, bool highlight) {
    if (p.kind == 0) {
        // BÀN GỖ: Vân sọc gỗ ngang + 4 đinh góc
        spr.fillRect(sx, sy, p.w, p.h, C_WOOD);
        spr.drawRect(sx, sy, p.w, p.h, C_BROWN);
        for (int y = sy + 3; y < sy + p.h - 2; y += 3) spr.drawFastHLine(sx + 2, y, p.w - 4, C_BROWN);
        spr.drawPixel(sx + 2, sy + 2, C_IKEA_YEL); spr.drawPixel(sx + p.w - 3, sy + 2, C_IKEA_YEL);
    }
    else if (p.kind == 1) {
        // SOFA ĐỎ: Đệm chia múi + tựa lưng
        spr.fillRect(sx, sy, p.w, p.h, C_RED);
        spr.fillRect(sx, sy, p.w, 4, C_DARKRED);
        spr.drawRect(sx, sy, p.w, p.h, C_DARKRED);
        spr.drawFastVLine(sx + p.w / 2, sy + 4, p.h - 4, C_DARKRED);
    }
    else if (p.kind == 2) {
        // GIƯỜNG XANH: Gối trắng + nếp gấp chăn
        spr.fillRect(sx, sy, p.w, p.h, C_IKEA_BLUE);
        spr.fillRect(sx + 2, sy + 2, 6, p.h - 4, C_WHITE);
        spr.drawFastVLine(sx + 10, sy + 1, p.h - 2, C_CYAN);
        spr.drawRect(sx, sy, p.w, p.h, C_BLUE);
    }
    else if (p.kind == 3) {
        // KỆ SÁCH: Thanh gỗ + gáy sách nhiều màu
        spr.fillRect(sx, sy, p.w, p.h, C_BROWN);
        spr.drawFastHLine(sx + 1, sy + p.h / 2, p.w - 2, C_IKEA_YEL);
        for (int x = sx + 3; x < sx + p.w - 3; x += 4) {
            spr.drawFastVLine(x, sy + 1, p.h / 2 - 1, (x % 8 == 0) ? C_RED : C_CYAN);
            spr.drawFastVLine(x + 1, sy + p.h / 2 + 1, p.h / 2 - 2, C_GREEN);
        }
    }
    else if (p.kind == 4) {
        // GIƯỜNG VÀNG: Gối trắng + nếp chăn cam
        spr.fillRect(sx, sy, p.w, p.h, C_ORANGE);
        spr.fillRect(sx + 2, sy + 2, 6, p.h - 4, C_WHITE);
        spr.drawFastVLine(sx + 10, sy + 1, p.h - 2, C_IKEA_YEL);
        spr.drawRect(sx, sy, p.w, p.h, C_BROWN);
    }
    else if (p.kind == 5) {
        // TỦ TÍM/XANH: Cánh tủ đôi + tay nắm
        spr.fillRect(sx, sy, p.w, p.h, C_PURPLE);
        spr.drawRect(sx, sy, p.w, p.h, C_GREEN);
        spr.drawFastVLine(sx + p.w / 2, sy + 1, p.h - 2, C_BLACK);
        spr.drawPixel(sx + p.w / 2 - 2, sy + p.h / 2, C_WHITE);
        spr.drawPixel(sx + p.w / 2 + 2, sy + p.h / 2, C_WHITE);
    }
    else if (p.kind == 6) {
        // CỘT TRỤ ĐÁ/BÊ TÔNG: Vân nứt đá & đốm sỏi
        spr.fillRect(sx, sy, p.w, p.h, C_LIGHTGRAY);
        spr.drawRect(sx, sy, p.w, p.h, C_GRAY);
        spr.drawRect(sx + 2, sy + 2, p.w - 4, p.h - 4, C_IKEA_BLUE);
        spr.drawLine(sx + 4, sy + 5, sx + 9, sy + 9, C_GRAY);
        spr.drawPixel(sx + 12, sy + 6, C_WHITE);
        spr.drawPixel(sx + 6, sy + 13, C_GRAY);
    }
    else if (p.kind == 7) {
        // GHẾ BÀNH CAM: Lòng đệm lún
        spr.fillRect(sx, sy, p.w, p.h, C_ORANGE);
        spr.drawRect(sx, sy, p.w, p.h, C_RED);
        spr.drawRect(sx + 3, sy + 3, p.w - 6, p.h - 6, C_DARKRED);
    }
    else if (p.kind == 8) {
        // CHẬU CÂY & CỎ: Đất nâu + tán lá nhiều lớp + đốm cỏ sáng
        spr.fillRect(sx + 2, sy + 2, p.w - 4, p.h - 4, C_BROWN);
        int cx = sx + p.w / 2, cy = sy + p.h / 2, r = p.w / 2 - 1;
        spr.fillCircle(cx, cy, r, C_DARKGREEN);
        spr.fillCircle(cx - 1, cy - 1, r - 2, C_GREEN);
        spr.drawPixel(cx - 2, cy - 2, C_IKEA_YEL);
        spr.drawPixel(cx + 2, cy - 1, C_IKEA_YEL);
        spr.drawPixel(cx, cy + 2, C_DARKGREEN);
    }
    else if (p.kind == 9) {
        // THÙNG GỖ SIÊU BỀN: Nan gỗ đóng đinh + thanh giằng chéo
        spr.fillRect(sx, sy, p.w, p.h, C_WOOD);
        for (int y = sy + 3; y < sy + p.h - 2; y += 4) spr.drawFastHLine(sx + 1, y, p.w - 2, C_BROWN);
        spr.drawRect(sx, sy, p.w, p.h, C_IKEA_YEL);
        spr.drawRect(sx + 2, sy + 2, p.w - 4, p.h - 4, C_BROWN);
        spr.drawLine(sx + 2, sy + 2, sx + p.w - 3, sy + p.h - 3, C_BROWN);
    }
    else if (p.kind == 10) {
        // ĐÈN ĐỨNG PHÁT SÁNG: Chao đèn có tâm sáng
        spr.fillCircle(sx + p.w / 2, sy + p.h / 2, p.w / 2, C_IKEA_YEL);
        spr.fillCircle(sx + p.w / 2, sy + p.h / 2, p.w / 4, C_WHITE);
        spr.drawCircle(sx + p.w / 2, sy + p.h / 2, p.w / 2, C_ORANGE);
    }
    else if (p.kind == 11) {
        // TIVI: Màn hình nhiễu sóng nhẹ
        spr.fillRect(sx, sy, p.w, p.h, C_GRAY);
        spr.fillRect(sx + 2, sy + 2, p.w - 6, p.h - 4, C_CYAN);
        spr.drawFastHLine(sx + 3, sy + 4, p.w - 8, C_WHITE);
    }

    if (highlight) {
        spr.drawRect(sx - 2, sy - 2, p.w + 4, p.h + 4, C_WHITE);
        spr.drawRect(sx - 1, sy - 1, p.w + 2, p.h + 2, C_IKEA_YEL);
    }
}


static void render3008() {
    int viewH = tftHeight - 24;
    int camX = constrain((int)px - tftWidth / 2, 0, MAP_W - tftWidth);
    int camY = constrain((int)py - viewH / 2, 0, MAP_H - viewH);
    int psx = (int)px - camX, psy = (int)py - camY + 14;

    spr.fillSprite(isNight ? C_BLACK : 0x3186);

    // 1. Vẽ gạch lát đá cho lối đi chính (chỉ vẽ phần nằm trong khung hình camera)
    if (!isNight) {
        int startX = -(camX % 16);
        int startY = 14 - (camY % 16);
        for (int gx = startX; gx < tftWidth; gx += 16) spr.drawFastVLine(gx, 14, viewH, 0x2945);
        for (int gy = startY; gy < tftHeight - 10; gy += 16) spr.drawFastHLine(0, gy, tftWidth, 0x2945);
    }

    // 2. Vẽ sàn từng khu vực kèm vân chất liệu (Gỗ / Gạch đá / Thảm)
    for (int pyIdx = 0; pyIdx < 4; pyIdx++) {
        for (int pxIdx = 0; pxIdx < 6; pxIdx++) {
            int sx = pxIdx * PLOT_SIZE + 12 - camX, sy = pyIdx * PLOT_SIZE + 12 - camY + 14;
            int pw = PLOT_SIZE - 24, ph = PLOT_SIZE - 24;
            if (sx + pw < 0 || sx > tftWidth || sy + ph < 14 || sy > tftHeight - 10) continue;
            int th = plotThemes[pyIdx * 6 + pxIdx];
            uint16_t pCol = (th == 0) ? 0x014B : (th == 1) ? 0x4A49 : (th == 2) ? 0x2184 : (th == 3) ? 0x4140 : (th == 4) ? 0x2945 : 0x528A;
            if (isNight) pCol = isBloodNight ? 0x1800 : 0x0841;

            spr.fillRect(sx, sy, pw, ph, pCol);

            // Vẽ texture sàn theo từng loại phòng (khi trời sáng)
            if (!isNight) {
                uint16_t texCol = (th == 0) ? 0x01CF : (th == 1) ? 0x5AEB : (th == 2) ? 0x3206 : (th == 3) ? 0x51A1 : (th == 4) ? 0x39E7 : 0x6B4D;
                if (th == 0 || th == 3) {
                    // Vân ván sàn gỗ ngang
                    for (int ly = sy + 14; ly < sy + ph - 2; ly += 14) spr.drawFastHLine(sx + 1, ly, pw - 2, texCol);
                } else if (th == 1 || th == 5) {
                    // Gạch men vuông Nhà Ăn / Khu Y Tế
                    for (int lx = sx + 16; lx < sx + pw - 2; lx += 16) spr.drawFastVLine(lx, sy + 1, ph - 2, texCol);
                    for (int ly = sy + 16; ly < sy + ph - 2; ly += 16) spr.drawFastHLine(sx + 1, ly, pw - 2, texCol);
                } else {
                    // Hạt đá nhám cho Kho Hàng / Thư Viện
                    for (int dy = sy + 16; dy < sy + ph - 6; dy += 20) {
                        for (int dx = sx + 12; dx < sx + pw - 6; dx += 22) {
                            spr.drawPixel(dx, dy, texCol);
                            spr.drawPixel(dx + 5, dy + 7, texCol);
                        }
                    }
                }
            }

            spr.drawRect(sx, sy, pw, ph, isNight ? 0x2104 : C_LIGHTGRAY);
            if (th == 2 && !isNight) spr.fillRect(sx + pw / 2, sy + 1, pw / 2 - 1, ph - 2, 0x3008);

            if (!isNight) {
                const char* zoneName = (th == 0) ? "GIUONG" :
                                       (th == 1) ? "NHA AN" :
                                       (th == 2) ? "THU VIEN" :
                                       (th == 3) ? "PHONG KHACH" :
                                       (th == 4) ? "KHO HANG" : "KHU Y TE";
                spr.setTextSize(1);
                spr.setTextColor(th == 5 ? C_RED : C_LIGHTGRAY, pCol);
                spr.setCursor(sx + 4, sy + 4);
                spr.printf("%c%d:%s", 'A' + pxIdx, pyIdx + 1, zoneName);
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

    // 1. Vẽ đồ vật (Bàn, kệ, giường...) TRƯỚC
    for (int i = 0; i < MAX_PROPS; i++) {
        if (!props[i].active || i == carriedIdx) continue;
        int sx = (int)props[i].x - camX, sy = (int)props[i].y - camY + 14;
        if (sx + props[i].w < -4 || sx > tftWidth + 4 || sy + props[i].h < 10 || sy > tftHeight - 6) continue;
        drawPropSpr(props[i], sx, sy, (i == hoverIdx));
    }

    // 2. Vẽ vật phẩm (Medkit, Thịt viên, Nước) SAU để nổi lên trên mặt bàn/kệ!
    for (int i = 0; i < MAX_SUPS; i++) {
        if (!sups[i].active) continue;
        int sx = (int)sups[i].x - camX, sy = (int)sups[i].y - camY + 14;
        if (sx < -10 || sx > tftWidth || sy < 10 || sy > tftHeight - 10) continue;
        if (sups[i].kind == 0) { spr.fillRect(sx, sy, 9, 7, C_WHITE); spr.fillRect(sx + 4, sy + 1, 2, 5, C_RED); spr.fillRect(sx + 2, sy + 3, 5, 2, C_RED); }
        else if (sups[i].kind == 1) spr.fillCircle(sx + 4, sy + 4, 4, C_ORANGE);
        else spr.fillRect(sx + 1, sy, 5, 7, C_CYAN);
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
