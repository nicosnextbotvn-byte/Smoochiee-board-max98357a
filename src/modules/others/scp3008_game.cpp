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
#define C_BROWN      0x8200
#define C_WOOD       0xA340
#define C_GRAY       0x4208
#define C_DARKGRAY   0x18E3
#define C_LIGHTGRAY  0x9CD3
#define C_SKIN       0xFE79

#define MAP_W 640
#define MAP_H 480
#define MAX_FURNITURE 32
#define MAX_SUPPLIES  16
#define MAX_ENEMIES   8

enum State3008 { ST_START, ST_PLAY, ST_OVER };
// Đồ nội thất: 0=Bàn gỗ, 1=Ghế Sofa đỏ, 2=Giường xanh, 3=Kệ hàng, 4=Cột siêu thị (cố định)
struct Prop { float x, y; int w, h, kind, hp; bool active; };
// Vật phẩm: 0=Medkit, 1=Thịt viên, 2=Nước tăng lực
struct Supply { float x, y; int kind; bool active; };
struct Staff { float x, y; int hp; bool active; };

static State3008 gState = ST_START;
static float px, py;
static int hp = 100, hunger = 100, dayNum = 1, carriedIdx = -1;
static int cycleTick = 0;
static const int HALF_DAY = 1500; // ~25s ngày, ~25s đêm
static bool isNight = false, isBloodNight = false;
static String curBgm = "";

static Prop props[MAX_FURNITURE];
static Supply sups[MAX_SUPPLIES];
static Staff staffs[MAX_ENEMIES];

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
    sups[i].x = random(24, MAP_W - 24);
    sups[i].y = random(24, MAP_H - 24);
    int r = random(100);
    sups[i].kind = (r < 35) ? 0 : (r < 80 ? 1 : 2); // 35% Medkit, 45% Thịt viên, 20% Nước
    sups[i].active = true;
}

static void resetWorld3008() {
    gState = ST_PLAY;
    px = MAP_W / 2; py = MAP_H / 2;
    hp = 100; hunger = 100; dayNum = 1; carriedIdx = -1;
    cycleTick = 0; isNight = false; isBloodNight = false; curBgm = "";

    int pIdx = 0;
    // Tạo các cột trụ siêu thị cố định
    for (int gx = 120; gx < MAP_W; gx += 180) {
        for (int gy = 120; gy < MAP_H; gy += 180) {
            if (pIdx < MAX_FURNITURE) {
                props[pIdx++] = {(float)gx, (float)gy, 18, 18, 4, 9999, true};
            }
        }
    }
    // Rải đồ nội thất Roblox 3008 (Bàn, Sofa, Giường, Kệ)
    while (pIdx < MAX_FURNITURE) {
        int k = random(4);
        int w = (k == 2) ? 22 : (k == 3 ? 26 : 18);
        int h = (k == 2) ? 14 : (k == 3 ? 10 : 12);
        float fx = random(30, MAP_W - 40);
        float fy = random(30, MAP_H - 40);
        if (abs(fx - px) < 40 && abs(fy - py) < 40) continue;
        props[pIdx++] = {fx, fy, w, h, k, 90, true};
    }
    for (int i = 0; i < MAX_SUPPLIES; i++) spawnSupply(i);
    for (int i = 0; i < MAX_ENEMIES; i++) {
        staffs[i] = {(float)random(40, MAP_W - 40), (float)random(40, MAP_H - 40), 50, (i < 4)};
    }
}
static void drawProp(const Prop &p, int sx, int sy) {
    if (p.kind == 0) {
        tft.fillRect(sx, sy, p.w, p.h, C_WOOD);
        tft.drawRect(sx, sy, p.w, p.h, C_BROWN);
    } else if (p.kind == 1) {
        tft.fillRect(sx, sy, p.w, p.h, C_RED);
        tft.fillRect(sx, sy, p.w, 3, C_DARKRED);
    } else if (p.kind == 2) {
        tft.fillRect(sx, sy, p.w, p.h, C_IKEA_BLUE);
        tft.fillRect(sx + 2, sy + 2, 5, p.h - 4, C_WHITE);
    } else if (p.kind == 3) {
        tft.fillRect(sx, sy, p.w, p.h, C_BROWN);
        tft.drawFastHLine(sx + 1, sy + p.h / 2, p.w - 2, C_IKEA_YEL);
    } else {
        tft.fillRect(sx, sy, p.w, p.h, C_LIGHTGRAY);
        tft.drawRect(sx, sy, p.w, p.h, C_IKEA_BLUE);
    }
}

static void render3008() {
    int camX = constrain((int)px - tftWidth / 2, 0, MAP_W - tftWidth);
    int camY = constrain((int)py - (tftHeight - 24) / 2, 0, MAP_H - (tftHeight - 24));

    uint16_t bgCol = !isNight ? C_DARKGRAY : (isBloodNight ? 0x2000 : C_BLACK);
    uint16_t gridCol = !isNight ? C_GRAY : (isBloodNight ? 0x4000 : 0x1082);
    tft.fillRect(0, 14, tftWidth, tftHeight - 24, bgCol);

    int startGx = -(camX % 32);
    int startGy = 14 - (camY % 32);
    for (int x = startGx; x < tftWidth; x += 32) tft.drawFastVLine(x, 14, tftHeight - 24, gridCol);
    for (int y = startGy; y < tftHeight - 10; y += 32) tft.drawFastHLine(0, y, tftWidth, gridCol);

    if (isNight) {
        int psx = (int)px - camX + 4, psy = (int)py - camY + 19;
        tft.drawCircle(psx, psy, 46, isBloodNight ? C_RED : C_GRAY);
    }

    for (int i = 0; i < MAX_SUPPLIES; i++) {
        if (!sups[i].active) continue;
        int sx = (int)sups[i].x - camX, sy = (int)sups[i].y - camY + 14;
        if (sx < -10 || sx > tftWidth || sy < 10 || sy > tftHeight - 10) continue;
        if (sups[i].kind == 0) {
            tft.fillRect(sx, sy, 8, 6, C_WHITE);
            tft.fillRect(sx + 3, sy + 1, 2, 4, C_RED);
            tft.fillRect(sx + 2, sy + 2, 4, 2, C_RED);
        } else if (sups[i].kind == 1) {
            tft.fillCircle(sx + 3, sy + 3, 3, C_ORANGE);
        } else {
            tft.fillRect(sx + 1, sy, 4, 6, C_CYAN);
        }
    }

    for (int i = 0; i < MAX_FURNITURE; i++) {
        if (!props[i].active || i == carriedIdx) continue;
        int sx = (int)props[i].x - camX, sy = (int)props[i].y - camY + 14;
        if (sx + props[i].w < 0 || sx > tftWidth || sy + props[i].h < 14 || sy > tftHeight - 10) continue;
        drawProp(props[i], sx, sy);
    }

    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (!staffs[i].active) continue;
        int sx = (int)staffs[i].x - camX, sy = (int)staffs[i].y - camY + 14;
        if (sx < -12 || sx > tftWidth || sy < 10 || sy > tftHeight - 10) continue;
        tft.fillRect(sx + 2, sy, 5, 4, C_WHITE);
        tft.fillRect(sx + 1, sy + 4, 7, 2, C_IKEA_YEL);
        tft.fillRect(sx + 1, sy + 6, 7, 2, C_IKEA_BLUE);
        tft.fillRect(sx + 1, sy + 8, 2, 4, C_GRAY);
        tft.fillRect(sx + 6, sy + 8, 2, 4, C_GRAY);
        if (isNight) tft.drawPixel(sx + 3, sy + 1, C_RED);
    }

    int psx = (int)px - camX, psy = (int)py - camY + 14;
    tft.fillRect(psx + 2, psy, 4, 3, C_SKIN);
    tft.fillRect(psx + 1, psy + 3, 6, 4, C_ORANGE);
    tft.fillRect(psx + 1, psy + 7, 2, 3, C_BLUE);
    tft.fillRect(psx + 5, psy + 7, 2, 3, C_BLUE);
    if (carriedIdx != -1) drawProp(props[carriedIdx], psx - 4, psy - 10);

    uint16_t hudCol = isBloodNight ? C_DARKRED : C_IKEA_BLUE;
    tft.fillRect(0, 0, tftWidth, 14, hudCol);
    tft.setTextSize(1); tft.setTextColor(C_IKEA_YEL, hudCol);
    tft.setCursor(3, 3);
    tft.printf("N%d %s", dayNum, !isNight ? "NGAY" : (isBloodNight ? "DEM DO!" : "DEM"));
    tft.setTextColor(C_WHITE, hudCol);
    tft.setCursor(74, 3); tft.printf("HP:%d", hp);
    tft.setCursor(120, 3); tft.printf("NO:%d%%", hunger);

    tft.fillRect(0, tftHeight - 10, tftWidth, 10, C_BLACK);
    tft.setTextColor(C_LIGHTGRAY, C_BLACK); tft.setCursor(4, tftHeight - 9);
    tft.print(carriedIdx == -1 ? "OK:Nhat noi that xay can cu" : "OK:Dat mon do xuong dat");
}
void scp3008_setup() {
    gState = ST_START;
    tft.fillScreen(C_IKEA_BLUE);
    tft.fillRect(10, 10, tftWidth - 20, 24, C_IKEA_YEL);
    tft.setTextSize(2); tft.setTextColor(C_IKEA_BLUE, C_IKEA_YEL);
    tft.setCursor(tftWidth / 2 - 48, 14); tft.print("SCP-3008");
    tft.setTextSize(1); tft.setTextColor(C_WHITE, C_IKEA_BLUE);
    tft.setCursor(12, 42); tft.print("- Nhan vien hien lanh vao BAN NGAY");
    tft.setCursor(12, 54); tft.print("- Bam OK: Nhat/Dat Giuong, Ban, Sofa");
    tft.setCursor(12, 66); tft.print("- Tim Medkit (+) & Thit vien hoi mau");
    tft.setCursor(12, 78); tft.print("- Canh giac DEM & DEM DO (Blood Night)!");
    tft.setTextColor(C_IKEA_YEL, C_IKEA_BLUE);
    tft.setCursor(28, tftHeight - 16); tft.print("An OK de vao sieu thi");
    scp3008_loop();
}

void scp3008_loop() {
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
                    int activeStaff = min(MAX_ENEMIES, 3 + dayNum);
                    for (int i = 0; i < activeStaff; i++) if (!staffs[i].active) {
                        staffs[i] = {(float)random(20, MAP_W - 20), (float)random(20, MAP_H - 20), 60, true};
                    }
                } else {
                    dayNum++; isBloodNight = false;
                    for (int i = 0; i < MAX_SUPPLIES; i++) if (!sups[i].active) spawnSupply(i);
                }
            }
            if (cycleTick % 150 == 0) { if (hunger > 0) hunger--; else hp -= 2; }

            float spd = 3.2f, nx = px, ny = py;
            if (check(UpPress))    ny -= spd;
            if (check(DownPress))  ny += spd;
            if (check(PrevPress))  nx -= spd;
            if (check(NextPress))  nx += spd;
            nx = constrain(nx, 4, MAP_W - 12);
            ny = constrain(ny, 4, MAP_H - 14);

            bool blocked = false;
            for (int i = 0; i < MAX_FURNITURE; i++) {
                if (props[i].active && i != carriedIdx && boxHit(nx, ny, 8, 10, props[i].x, props[i].y, props[i].w, props[i].h)) {
                    blocked = true; break;
                }
            }
            if (!blocked) { px = nx; py = ny; }

            if (check(SelPress)) {
                if (carriedIdx == -1) {
                    for (int i = 0; i < MAX_FURNITURE; i++) {
                        if (props[i].active && props[i].kind != 4 && abs(px - props[i].x) < 22 && abs(py - props[i].y) < 22) {
                            carriedIdx = i; sfx3008("pickup", 1050, 35); break;
                        }
                    }
                } else {
                    props[carriedIdx].x = px - 4;
                    props[carriedIdx].y = py + 11;
                    carriedIdx = -1;
                    sfx3008("place", 700, 45);
                }
            }

            for (int i = 0; i < MAX_SUPPLIES; i++) {
                if (!sups[i].active) continue;
                if (boxHit(px, py, 8, 10, sups[i].x, sups[i].y, 8, 6)) {
                    if (sups[i].kind == 0) { hp = min(100, hp + 40); sfx3008("medkit", 1400, 50); }
                    else if (sups[i].kind == 1) { hunger = min(100, hunger + 30); hp = min(100, hp + 10); sfx3008("eat", 1200, 40); }
                    else { hunger = min(100, hunger + 15); sfx3008("eat", 1300, 30); }
                    sups[i].active = false;
                }
            }

            float eSpd = !isNight ? 0.6f : (isBloodNight ? 2.1f : 1.45f);
            for (int i = 0; i < MAX_ENEMIES; i++) {
                if (!staffs[i].active) continue;
                float dx = px - staffs[i].x, dy = py - staffs[i].y, dist = sqrt(dx * dx + dy * dy);
                if (!isNight) {
                    staffs[i].x = constrain(staffs[i].x + cos(cycleTick * 0.03f + i) * eSpd, 10, MAP_W - 20);
                    staffs[i].y = constrain(staffs[i].y + sin(cycleTick * 0.03f + i) * eSpd, 10, MAP_H - 20);
                } else if (dist > 1.0f) {
                    float ex = staffs[i].x + (dx / dist) * eSpd, ey = staffs[i].y + (dy / dist) * eSpd;
                    bool hitProp = false;
                    for (int f = 0; f < MAX_FURNITURE; f++) {
                        if (props[f].active && f != carriedIdx && boxHit(ex, ey, 9, 12, props[f].x, props[f].y, props[f].w, props[f].h)) {
                            hitProp = true;
                            if (props[f].kind != 4 && --props[f].hp <= 0) { props[f].active = false; sfx3008("hurt", 160, 70); }
                            break;
                        }
                    }
                    if (!hitProp) { staffs[i].x = ex; staffs[i].y = ey; }
                    if (dist < 10.0f && cycleTick % 18 == 0) {
                        hp -= (isBloodNight ? 15 : 9);
                        sfx3008("hurt", 220, 60);
                    }
                }
            }

            if (hp <= 0) {
                hp = 0; gState = ST_OVER; sfx3008("gameover", 180, 350);
                tft.fillScreen(C_BLACK);
                tft.setTextSize(2); tft.setTextColor(C_RED, C_BLACK);
                tft.setCursor(tftWidth / 2 - 64, 34); tft.print("BAN DA HY SINH");
                tft.setTextSize(1); tft.setTextColor(C_WHITE, C_BLACK);
                tft.setCursor(tftWidth / 2 - 68, 64); tft.printf("Song sot: %d ngay dem", dayNum);
                tft.setTextColor(C_IKEA_YEL, C_BLACK);
                tft.setCursor(tftWidth / 2 - 54, 88); tft.print("An OK de choi lai");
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
