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
#define C_DARKGRAY   0x18E3
#define C_LIGHTGRAY  0x9CD3
#define C_SKIN       0xFE79

#define MAP_W 960
#define MAP_H 720
#define PLOT_SIZE 240 // Chia bản đồ thành 4x3 = 12 ô Plot lớn
#define MAX_PROPS   64
#define MAX_SUPS    24
#define MAX_STAFF   10

enum State3008 { ST_START, ST_PLAY, ST_OVER };
// kind: 0=Ban go, 1=Sofa do, 2=Giuong xanh, 3=Ke sach, 4=Giuong vang, 5=Tu tim/xanh, 6=Cot tru co dinh
struct Prop { float x, y; int w, h, kind, hp; bool active; };
struct Supply { float x, y; int kind; bool active; };
struct Staff { float x, y; bool active; };

 static TFT_eSPI sprHost = TFT_eSPI();
static TFT_eSprite spr = TFT_eSprite(&sprHost);
static bool sprReady = false;

static State3008 gState = ST_START;
static float px, py, stamina = 100.0f;
static int hp = 100, hunger = 100, dayNum = 1;
static int hoverIdx = -1, carriedIdx = -1;
static int cycleTick = 0;
static const int HALF_DAY = 1600;
static bool isNight = false, isBloodNight = false;
static String curBgm = "";
static int plotThemes[12]; // Chủ đề màu từng ô Plot

static Prop props[MAX_PROPS];
static Supply sups[MAX_SUPS];
static Staff staffs[MAX_STAFF];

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
    hoverIdx = -1; carriedIdx = -1;
    cycleTick = 0; isNight = false; isBloodNight = false; curBgm = "";

    int pIdx = 0;
    // Đặt cột trụ lớn tại giao điểm các Plot (giống Pillar trong Roblox 3008)
    for (int gx = 0; gx <= MAP_W; gx += PLOT_SIZE) {
        for (int gy = 0; gy <= MAP_H; gy += PLOT_SIZE) {
            if (pIdx < MAX_PROPS) props[pIdx++] = {(float)gx - 12, (float)gy - 12, 24, 24, 6, 9999, true};
        }
    }

    // Tạo 12 ô Plot theo từng chủ đề màu sắc Roblox 3008
    for (int pyIdx = 0; pyIdx < 3; pyIdx++) {
        for (int pxIdx = 0; pxIdx < 4; pxIdx++) {
            int cell = pyIdx * 4 + pxIdx;
            int theme = random(5); // 0:Bed Display, 1:Cafeteria, 2:Green&Purple, 3:Living Room, 4:Medkits
            plotThemes[cell] = theme;
            int ox = pxIdx * PLOT_SIZE + 28;
            int oy = pyIdx * PLOT_SIZE + 28;

            for (int k = 0; k < 4 && pIdx < MAX_PROPS; k++) {
                int itemKind = (theme == 0) ? (k % 2 == 0 ? 2 : 4) :
                               (theme == 1) ? 0 :
                               (theme == 2) ? 5 :
                               (theme == 3) ? (k % 2 == 0 ? 1 : 3) : 0;
                int w = (itemKind == 2 || itemKind == 4) ? 28 : (itemKind == 3 ? 32 : 22);
                int h = (itemKind == 2 || itemKind == 4) ? 16 : (itemKind == 3 ? 12 : 14);
                float fx = ox + (k % 2) * 95 + random(0, 20);
                float fy = oy + (k / 2) * 85 + random(0, 20);
                if (abs(fx - px) < 45 && abs(fy - py) < 45) continue;
                props[pIdx++] = {fx, fy, w, h, itemKind, 100, true};
            }
        }
    }
    while (pIdx < MAX_PROPS) props[pIdx++].active = false;
    for (int i = 0; i < MAX_SUPS; i++) spawnSupply(i);
    for (int i = 0; i < MAX_STAFF; i++) {
        staffs[i] = {(float)random(40, MAP_W - 40), (float)random(40, MAP_H - 40), (i < 5)};
    }
}

static void drawPropSpr(const Prop &p, int sx, int sy, bool highlight) {
    if (p.kind == 0) { // Bàn gỗ IKEA
        spr.fillRect(sx, sy, p.w, p.h, C_WOOD);
        spr.drawRect(sx, sy, p.w, p.h, C_BROWN);
    } else if (p.kind == 1) { // Sofa đỏ
        spr.fillRect(sx, sy, p.w, p.h, C_RED);
        spr.fillRect(sx, sy, p.w, 4, C_DARKRED);
    } else if (p.kind == 2) { // Giường xanh
        spr.fillRect(sx, sy, p.w, p.h, C_IKEA_BLUE);
        spr.fillRect(sx + 2, sy + 2, 6, p.h - 4, C_WHITE);
    } else if (p.kind == 3) { // Kệ hàng vàng-nâu
        spr.fillRect(sx, sy, p.w, p.h, C_BROWN);
        spr.drawFastHLine(sx + 1, sy + p.h / 2, p.w - 2, C_IKEA_YEL);
    } else if (p.kind == 4) { // Giường vàng
        spr.fillRect(sx, sy, p.w, p.h, C_ORANGE);
        spr.fillRect(sx + 2, sy + 2, 6, p.h - 4, C_WHITE);
    } else if (p.kind == 5) { // Tủ Green & Purple Room
        spr.fillRect(sx, sy, p.w, p.h, C_PURPLE);
        spr.drawRect(sx, sy, p.w, p.h, C_GREEN);
    } else { // Cột trụ siêu thị
        spr.fillRect(sx, sy, p.w, p.h, C_LIGHTGRAY);
        spr.drawRect(sx, sy, p.w, p.h, C_IKEA_BLUE);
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

    // 1. Vẽ nền lối đi & từng ô Plot theo màu chủ đề Roblox 3008
    spr.fillSprite(isNight ? C_BLACK : 0x3186);
    for (int pyIdx = 0; pyIdx < 3; pyIdx++) {
        for (int pxIdx = 0; pxIdx < 4; pxIdx++) {
            int sx = pxIdx * PLOT_SIZE + 16 - camX;
            int sy = pyIdx * PLOT_SIZE + 16 - camY + 14;
            int pw = PLOT_SIZE - 32, ph = PLOT_SIZE - 32;
            if (sx + pw < 0 || sx > tftWidth || sy + ph < 14 || sy > tftHeight - 10) continue;

            int th = plotThemes[pyIdx * 4 + pxIdx];
            uint16_t pCol = (th == 0) ? 0x014B : // Xanh dương đậm (Bed Display)
                            (th == 1) ? 0x4A49 : // Xám sáng (Cafeteria)
                            (th == 2) ? 0x2184 : // Xanh rêu (Green & Purple)
                            (th == 3) ? 0x4140 : // Nâu sàn gỗ (Living Room)
                                        0x2945;  // Xám y tế (Medkits)
            if (isNight) pCol = isBloodNight ? 0x1800 : 0x0841;
            spr.fillRect(sx, sy, pw, ph, pCol);
            spr.drawRect(sx, sy, pw, ph, isNight ? 0x2104 : C_LIGHTGRAY);
            if (th == 2 && !isNight) {
                spr.fillRect(sx + pw / 2, sy + 1, pw / 2 - 1, ph - 2, 0x3008); // Nửa phòng màu tím
            }
        }
    }

    // 2. Nếu là ban đêm: Vẽ vùng sáng đèn pin ấm quanh người chơi
    if (isNight) {
        uint16_t lightCol = isBloodNight ? 0x3800 : 0x2942;
        uint16_t coreCol  = isBloodNight ? 0x5000 : 0x4204;
        spr.fillCircle(psx + 4, psy + 5, 62, lightCol);
        spr.fillCircle(psx + 4, psy + 5, 36, coreCol);
        spr.drawCircle(psx + 4, psy + 5, 62, isBloodNight ? C_RED : C_IKEA_YEL);
    }

    // 3. Vẽ vật phẩm tiêu thụ
    for (int i = 0; i < MAX_SUPS; i++) {
        if (!sups[i].active) continue;
        int sx = (int)sups[i].x - camX, sy = (int)sups[i].y - camY + 14;
        if (sx < -10 || sx > tftWidth || sy < 10 || sy > tftHeight - 10) continue;
        if (sups[i].kind == 0) {
            spr.fillRect(sx, sy, 9, 7, C_WHITE);
            spr.fillRect(sx + 4, sy + 1, 2, 5, C_RED);
            spr.fillRect(sx + 2, sy + 3, 5, 2, C_RED);
        } else if (sups[i].kind == 1) {
            spr.fillCircle(sx + 4, sy + 4, 4, C_ORANGE);
        } else {
            spr.fillRect(sx + 1, sy, 5, 7, C_CYAN);
        }
    }

    // 4. Vẽ đồ nội thất (có viền sáng khi đứng gần)
    for (int i = 0; i < MAX_PROPS; i++) {
        if (!props[i].active || i == carriedIdx) continue;
        int sx = (int)props[i].x - camX, sy = (int)props[i].y - camY + 14;
        if (sx + props[i].w < -4 || sx > tftWidth + 4 || sy + props[i].h < 10 || sy > tftHeight - 6) continue;
        drawPropSpr(props[i], sx, sy, (i == hoverIdx));
    }

    // 5. Vẽ Nhân viên SCP-3008-2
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

    // 6. Vẽ Người chơi & Khung đặt đồ mờ khi đang vác
    // 6. Vẽ Người chơi & Món đồ xoay vòng tròn quanh người chơi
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

    // 7. HUD trên cùng & Hướng dẫn đáy
    uint16_t hudCol = isBloodNight ? C_DARKRED : C_IKEA_BLUE;
    spr.fillRect(0, 0, tftWidth, 14, hudCol);
    spr.setTextSize(1); spr.setTextColor(C_IKEA_YEL, hudCol);
    spr.setCursor(3, 3);
    spr.printf("N%d %s", dayNum, !isNight ? "NGAY" : (isBloodNight ? "DEM DO" : "DEM"));
    spr.setTextColor(C_WHITE, hudCol);
    spr.setCursor(66, 3); spr.printf("HP:%d", hp);
    spr.setCursor(110, 3); spr.printf("NO:%d", hunger);
    spr.setTextColor(sprintMode ? C_CYAN : C_GREEN, hudCol);
    spr.setCursor(tftWidth - 48, 3); spr.printf("CHAY:%d", (int)stamina);

    spr.fillRect(0, tftHeight - 10, tftWidth, 10, C_BLACK);
    spr.setTextColor(C_LIGHTGRAY, C_BLACK); spr.setCursor(4, tftHeight - 9);
    if (carriedIdx != -1) spr.print("Giu TRAI/PHAI 1s:Xoay | OK:Dat xuong");
    else if (hoverIdx != -1) spr.print("Nhan OK de CAM mon do nay len!");
    else spr.print(sprintMode ? "DANG CHAY NHANH (OK de tat)" : "OK:Bat/Tat Chay nhanh (Sprint)");

    tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer());
}

void scp3008_setup() {
    if (!sprReady) {
        spr.setColorDepth(16);
        spr.createSprite(tftWidth, tftHeight);
        sprReady = true;
    }
    gState = ST_START;
    spr.fillSprite(C_IKEA_BLUE);
    spr.fillRect(10, 8, tftWidth - 20, 22, C_IKEA_YEL);
    spr.setTextSize(2); spr.setTextColor(C_IKEA_BLUE, C_IKEA_YEL);
    spr.setCursor(tftWidth / 2 - 48, 11); spr.print("SCP-3008");
    spr.setTextSize(1); spr.setTextColor(C_WHITE, C_IKEA_BLUE);
    spr.setCursor(10, 38); spr.print("- Den gan do vat (vien sang) -> OK: Cam");
    spr.setCursor(10, 50); spr.print("- Khi dang cam: TRAI/PHAI de Xoay, OK: Dat");
    spr.setCursor(10, 62); spr.print("- Tay khong + Giu OK: Chay nuoc rut!");
    spr.setCursor(10, 74); spr.print("- Nhan vien 3008-2 san duoi vao BAN DEM");
    spr.setTextColor(C_IKEA_YEL, C_IKEA_BLUE);
    spr.setCursor(28, tftHeight - 16); spr.print("An OK de vao sieu thi");
    tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer());
    scp3008_loop();
}


static float holdAngle = 270.0f; // Góc đặt đồ quanh người chơi (270 độ = phía trên đầu)
static int lastQuarter = 3;
static bool sprintMode = false;

void scp3008_loop() {
    static unsigned long lrHoldStart = 0;
 
    static int lrHoldDir = 0; // -1: Trái, 1: Phải, 0: Không giữ

    while (true) {
        if (check(EscPress)) { stopAudioPlayback(); returnToMenu = true; break; }
        if (gState == ST_START) {
            if (check(SelPress)) { sfx3008("pickup", 950, 40); resetWorld3008(); }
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

            // Nút OK độc lập: Chỉ dùng để Đặt đồ / Cầm đồ / Bật-Tắt Chạy nhanh
            if (check(SelPress)) {
                if (carriedIdx != -1) {
                    float rad = holdAngle * 3.14159f / 180.0f;
                    float radius = 16.0f + max(props[carriedIdx].w, props[carriedIdx].h) / 2.0f;
                    float wx = px + 4 + cos(rad) * radius - props[carriedIdx].w / 2.0f;
                    float wy = py + 5 + sin(rad) * radius - props[carriedIdx].h / 2.0f;

                    props[carriedIdx].x = constrain(wx, 8, MAP_W - props[carriedIdx].w - 8);
                    props[carriedIdx].y = constrain(wy, 8, MAP_H - props[carriedIdx].h - 8);
                    carriedIdx = -1;
                    lrHoldDir = 0;
                    sfx3008("place", 700, 50);
                } else if (hoverIdx != -1) {
                    carriedIdx = hoverIdx;
                    hoverIdx = -1;
                    holdAngle = 270.0f;
                    lastQuarter = 3;
                    sprintMode = false;
                    sfx3008("pickup", 1050, 35);
                } else {
                    sprintMode = !sprintMode;
                    sfx3008("pickup", sprintMode ? 1400 : 800, 25);
                }
            }

            // Đọc phím điều hướng
            bool upNow    = check(UpPress);
            bool downNow  = check(DownPress);
            bool leftNow  = check(PrevPress);
            bool rightNow = check(NextPress);

            // Kiểm tra ấn giữ Trái / Phải đủ 1 giây (1000ms) khi đang cầm đồ để xoay từ từ quanh người chơi
            bool isRotatingAround = false;
            if (carriedIdx != -1 && (leftNow || rightNow)) {
                int curDir = leftNow ? -1 : 1;
                if (lrHoldDir != curDir) {
                    lrHoldDir = curDir;
                    lrHoldStart = millis();
                } else if (millis() - lrHoldStart >= 1000) {
                    isRotatingAround = true;
                    holdAngle += curDir * 3.0f; // Xoay từ từ 3 độ mỗi khung hình (~180 độ/giây)
                    if (holdAngle >= 360.0f) holdAngle -= 360.0f;
                    if (holdAngle < 0.0f)    holdAngle += 360.0f;

                    // Tự động đổi chiều ngang/dọc của vật khi xoay qua các góc 90 độ
                    int q = ((int)(holdAngle + 45.0f) / 90) % 4;
                    if (q != lastQuarter) {
                        lastQuarter = q;
                        int tmp = props[carriedIdx].w;
                        props[carriedIdx].w = props[carriedIdx].h;
                        props[carriedIdx].h = tmp;
                        sfx3008("pickup", 1250, 15);
                    }
                }
            } else {
                lrHoldDir = 0;
            }

            // Di chuyển nhân vật 4 hướng (khi đang xoay đồ tại chỗ thì tạm đứng yên để căn góc cho chuẩn)
            bool moving = false;
            float spd = 4.2f;
            if (sprintMode && carriedIdx == -1 && stamina > 2.0f) spd = 7.2f;
            else if (sprintMode && stamina <= 2.0f) sprintMode = false;

            float nx = px, ny = py;
            if (upNow)   { ny -= spd; moving = true; }
            if (downNow) { ny += spd; moving = true; }
            if (!isRotatingAround) {
                if (leftNow)  { nx -= spd; moving = true; }
                if (rightNow) { nx += spd; moving = true; }
            }

            if (sprintMode && moving) stamina = max(0.0f, stamina - 0.85f);
            else stamina = min(100.0f, stamina + 0.55f);

            nx = constrain(nx, 6, MAP_W - 14);
            ny = constrain(ny, 6, MAP_H - 16);

            bool blocked = false;
            for (int i = 0; i < MAX_PROPS; i++) {
                if (props[i].active && i != carriedIdx && boxHit(nx, ny, 9, 11, props[i].x, props[i].y, props[i].w, props[i].h)) {
                    blocked = true; break;
                }
            }
            if (!blocked) { px = nx; py = ny; }

            hoverIdx = -1;
            if (carriedIdx == -1) {
                float bestDist = 32.0f;
                for (int i = 0; i < MAX_PROPS; i++) {
                    if (!props[i].active || props[i].kind == 6) continue;
                    float cx = props[i].x + props[i].w / 2.0f;
                    float cy = props[i].y + props[i].h / 2.0f;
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

            float eSpd = !isNight ? 0.9f : (isBloodNight ? 3.5f : 2.7f);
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
                    if (dist < 11.0f && cycleTick % 18 == 0) {
                        hp -= (isBloodNight ? 14 : 8);
                        sfx3008("hurt", 220, 60);
                    }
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

            }

            // Nhặt Medkit / Thịt viên
            for (int i = 0; i < MAX_SUPS; i++) {
                if (!sups[i].active) continue;
                if (boxHit(px, py, 9, 11, sups[i].x, sups[i].y, 9, 7)) {
                    if (sups[i].kind == 0) { hp = min(100, hp + 40); sfx3008("medkit", 1400, 50); }
                    else if (sups[i].kind == 1) { hunger = min(100, hunger + 30); hp = min(100, hp + 10); sfx3008("eat", 1200, 40); }
                    else { stamina = 100.0f; hunger = min(100, hunger + 15); sfx3008("eat", 1300, 30); }
                    sups[i].active = false;
                }
            }

            // AI Nhân viên SCP-3008-2 (Chậm hơn Sprint của người chơi)
            float eSpd = !isNight ? 0.9f : (isBloodNight ? 3.5f : 2.7f);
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
                    if (dist < 11.0f && cycleTick % 18 == 0) {
                        hp -= (isBloodNight ? 14 : 8);
                        sfx3008("hurt", 220, 60);
                    }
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

