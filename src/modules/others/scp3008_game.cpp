#include "scp3008_game.h"
#include "core/display.h"
#include "core/mykeyboard.h"
#include "modules/others/audio.h"
#include <SD.h>
#include <globals.h>

#define C_BLACK      0x0000
#define C_WHITE      0xFFFF
#define C_RED        0xF800
#define C_GREEN      0x07E0
#define C_BLUE       0x001F
#define C_CYAN       0x07FF
#define C_IKEA_BLUE  0x0295
#define C_IKEA_YEL   0xFFE0
#define C_ORANGE     0xFD20
#define C_BROWN      0x8200
#define C_GRAY       0x4208
#define C_DARKGRAY   0x18E3
#define C_LIGHTGRAY  0x9CD3
#define C_SKIN       0xFE79

enum GameState3008 { STATE_3008_START, STATE_3008_PLAY, STATE_3008_OVER };
struct Entity { float x, y, oldX, oldY; bool active; int type; };

#define MAX_ITEMS   12
#define MAX_WALLS   25
#define MAX_ENEMIES 6

static GameState3008 gState = STATE_3008_START;
static float px, py, oldPx, oldPy;
static int hp = 100, hunger = 100, wood = 4, dayCount = 1;
static int lastHp = -1, lastHunger = -1, lastWood = -1, lastDay = -1;
static bool lastNightMode = false, isNight = false, fullRedraw = true;
static int cycleTick = 0;
static const int HALF_CYCLE = 1800;
static String currentBgm = "";

static Entity items[MAX_ITEMS], walls[MAX_WALLS], enemies[MAX_ENEMIES];

static void play3008Sfx(const char *name, unsigned int freq, unsigned long dur) {
    if (!bruceConfig.soundEnabled) return;
    String mp3 = "/3008_sfx/" + String(name) + ".mp3";
    String wav = "/3008_sfx/" + String(name) + ".wav";
    if (SD.exists(mp3)) { stopAudioPlayback(); playAudioFile(&SD, mp3, PLAYBACK_ASYNC); currentBgm = ""; return; }
    if (SD.exists(wav)) { stopAudioPlayback(); playAudioFile(&SD, wav, PLAYBACK_ASYNC); currentBgm = ""; return; }
    if (freq > 0) _tone(freq, dur, PLAYBACK_ASYNC);
}

static void update3008Bgm() {
    if (!bruceConfig.soundEnabled) return;
    String target = isNight ? "bgm_night" : "bgm_day";
    if (currentBgm != target) {
        String mp3 = "/3008_sfx/" + target + ".mp3";
        String wav = "/3008_sfx/" + target + ".wav";
        if (SD.exists(mp3)) { stopAudioPlayback(); playAudioFile(&SD, mp3, PLAYBACK_ASYNC); currentBgm = target; }
        else if (SD.exists(wav)) { stopAudioPlayback(); playAudioFile(&SD, wav, PLAYBACK_ASYNC); currentBgm = target; }
    }
}

static void spawnItem(int idx) {
    items[idx].x = random(14, tftWidth - 18);
    items[idx].y = random(22, tftHeight - 18);
    items[idx].type = (random(100) < 60) ? 0 : 1;
    items[idx].active = true;
}

static void spawnEnemy(int idx) {
    int edge = random(4);
    if (edge == 0) { enemies[idx].x = 6; enemies[idx].y = random(20, tftHeight - 14); }
    else if (edge == 1) { enemies[idx].x = tftWidth - 14; enemies[idx].y = random(20, tftHeight - 14); }
    else if (edge == 2) { enemies[idx].x = random(10, tftWidth - 14); enemies[idx].y = 18; }
    else { enemies[idx].x = random(10, tftWidth - 14); enemies[idx].y = tftHeight - 14; }
    enemies[idx].oldX = enemies[idx].x; enemies[idx].oldY = enemies[idx].y;
    enemies[idx].type = 30 + dayCount * 10; enemies[idx].active = true;
}

static void reset3008Game() {
    gState = STATE_3008_PLAY;
    px = tftWidth / 2; py = tftHeight / 2; oldPx = px; oldPy = py;
    hp = 100; hunger = 100; wood = 4; dayCount = 1;
    cycleTick = 0; isNight = false; currentBgm = "";
    lastHp = -1; lastHunger = -1; lastWood = -1; lastDay = -1;
    for (int i = 0; i < MAX_WALLS; i++) walls[i].active = false;
    for (int i = 0; i < MAX_ENEMIES; i++) enemies[i].active = false;
    for (int i = 0; i < MAX_ITEMS; i++) { if (i < 7) spawnItem(i); else items[i].active = false; }
    fullRedraw = true;
}
static void drawPlayer(int x, int y) {
    tft.fillRect(x + 2, y, 4, 3, C_SKIN);
    tft.fillRect(x + 1, y + 3, 6, 4, C_CYAN);
    tft.fillRect(x + 1, y + 7, 2, 3, C_BLUE);
    tft.fillRect(x + 5, y + 7, 2, 3, C_BLUE);
}

static void drawStaffEnemy(int x, int y) {
    tft.fillRect(x + 2, y, 5, 4, C_WHITE);
    tft.fillRect(x + 1, y + 4, 7, 2, C_IKEA_YEL);
    tft.fillRect(x + 1, y + 6, 7, 2, C_IKEA_BLUE);
    tft.fillRect(x + 1, y + 8, 2, 4, C_DARKGRAY);
    tft.fillRect(x + 6, y + 8, 2, 4, C_DARKGRAY);
}

static void eraseEntityBox(int x, int y, int w, int h) {
    tft.fillRect(x, y, w, h, isNight ? C_BLACK : C_DARKGRAY);
}

static void updateHUD3008(bool force) {
    if (force || hp != lastHp || hunger != lastHunger || wood != lastWood || dayCount != lastDay || isNight != lastNightMode) {
        tft.fillRect(0, 0, tftWidth, 14, C_IKEA_BLUE);
        tft.setTextSize(1); tft.setTextColor(C_IKEA_YEL, C_IKEA_BLUE);
        tft.setCursor(3, 3); tft.printf("N%d %s", dayCount, isNight ? "[DEM]" : "[NGAY]");
        tft.setTextColor(C_WHITE, C_IKEA_BLUE);
        tft.setCursor(68, 3); tft.printf("HP:%d", hp);
        tft.setCursor(116, 3); tft.printf("NO:%d%%", hunger);
        tft.setTextColor(C_ORANGE, C_IKEA_BLUE);
        tft.setCursor(tftWidth - 46, 3); tft.printf("GO:%d", wood);
        lastHp = hp; lastHunger = hunger; lastWood = wood; lastDay = dayCount; lastNightMode = isNight;
    }
}

static void drawWorldStatic() {
    uint16_t floorCol = isNight ? C_BLACK : C_DARKGRAY;
    tft.fillRect(0, 14, tftWidth, tftHeight - 25, floorCol);
    uint16_t gridCol = isNight ? 0x0841 : C_GRAY;
    for (int gx = 16; gx < tftWidth; gx += 24) tft.drawFastVLine(gx, 14, tftHeight - 25, gridCol);
    for (int gy = 26; gy < tftHeight - 12; gy += 24) tft.drawFastHLine(0, gy, tftWidth, gridCol);

    for (int i = 0; i < MAX_ITEMS; i++) {
        if (!items[i].active) continue;
        if (items[i].type == 0) { tft.fillRect(items[i].x, items[i].y, 7, 5, C_BROWN); tft.drawRect(items[i].x, items[i].y, 7, 5, C_ORANGE); }
        else { tft.fillCircle(items[i].x + 3, items[i].y + 3, 3, C_RED); tft.drawPixel(items[i].x + 2, items[i].y + 2, C_WHITE); }
    }
    for (int i = 0; i < MAX_WALLS; i++) {
        if (!walls[i].active) continue;
        tft.fillRect(walls[i].x, walls[i].y, 10, 10, C_BROWN);
        tft.drawRect(walls[i].x, walls[i].y, 10, 10, C_IKEA_YEL);
    }
    tft.fillRect(0, tftHeight - 11, tftWidth, 11, C_BLACK);
    tft.setTextSize(1); tft.setTextColor(C_LIGHTGRAY, C_BLACK);
    tft.setCursor(4, tftHeight - 9); tft.print("Phim:Di chuyen  OK:Xay tuong(2 Go)");
}

static void show3008Start() {
    tft.fillScreen(C_IKEA_BLUE);
    tft.fillRect(10, 12, tftWidth - 20, 26, C_IKEA_YEL);
    tft.setTextSize(2); tft.setTextColor(C_IKEA_BLUE, C_IKEA_YEL);
    tft.setCursor(tftWidth / 2 - 48, 17); tft.print("SCP-3008");
    tft.setTextSize(1); tft.setTextColor(C_WHITE, C_IKEA_BLUE);
    tft.setCursor(14, 46); tft.print("SIEU THI NOI THAT VO TAN");
    tft.setCursor(14, 62); tft.print("- Ban ngay: Nhat Go & Thit vien");
    tft.setCursor(14, 74); tft.print("- Bam OK: Dat tuong chan (2 Go)");
    tft.setCursor(14, 86); tft.print("- Ban dem: Tranh nhan vien 3008-2!");
    tft.setTextColor(C_IKEA_YEL, C_IKEA_BLUE);
    tft.setCursor(26, tftHeight - 18); tft.print("Nhan OK de bat dau sinh ton");
}

static void show3008GameOver() {
    play3008Sfx("gameover", 180, 350);
    tft.fillScreen(C_BLACK);
    tft.setTextSize(2); tft.setTextColor(C_RED, C_BLACK);
    tft.setCursor(tftWidth / 2 - 64, 34); tft.print("BAN DA HY SINH");
    tft.setTextSize(1); tft.setTextColor(C_WHITE, C_BLACK);
    tft.setCursor(tftWidth / 2 - 68, 64); tft.printf("Song sot duoc: %d ngay dem", dayCount);
    tft.setTextColor(C_IKEA_YEL, C_BLACK);
    tft.setCursor(tftWidth / 2 - 54, 88); tft.print("An OK de choi lai");
}

void scp3008_setup() { gState = STATE_3008_START; show3008Start(); scp3008_loop(); }

void scp3008_loop() {
    while (true) {
        if (check(EscPress)) { stopAudioPlayback(); returnToMenu = true; break; }
        if (gState == STATE_3008_START) {
            if (check(SelPress)) { play3008Sfx("build", 900, 50); reset3008Game(); }
        } else if (gState == STATE_3008_PLAY) {
            update3008Bgm();
            if (++cycleTick >= HALF_CYCLE) {
                cycleTick = 0; isNight = !isNight; fullRedraw = true;
                if (isNight) {
                    play3008Sfx("night_alarm", 300, 150);
                    int spawnCount = min(MAX_ENEMIES, 1 + dayCount);
                    for (int i = 0; i < spawnCount; i++) spawnEnemy(i);
                } else {
                    dayCount++;
                    for (int i = 0; i < MAX_ENEMIES; i++) enemies[i].active = false;
                    for (int i = 0; i < MAX_ITEMS; i++) if (!items[i].active && random(100) < 50) spawnItem(i);
                }
            }
            if (cycleTick % 120 == 0) { if (hunger > 0) hunger--; else hp -= 2; }
            oldPx = px; oldPy = py; float speed = 1.8f;
            if (check(UpPress)) py -= speed;
            if (check(DownPress)) py += speed;
            if (check(PrevPress)) px -= speed;
            if (check(NextPress)) px += speed;
            px = constrain(px, 2, tftWidth - 10);
            py = constrain(py, 16, tftHeight - 22);

            if (check(SelPress)) {
                if (wood >= 2) {
                    for (int i = 0; i < MAX_WALLS; i++) {
                        if (!walls[i].active) {
                            walls[i].x = ((int)px / 10) * 10; walls[i].y = ((int)py / 10) * 10;
                            walls[i].type = 60; walls[i].active = true; wood -= 2;
                            play3008Sfx("build", 650, 45); fullRedraw = true; break;
                        }
                    }
                } else _tone(200, 30, PLAYBACK_ASYNC);
            }
            for (int i = 0; i < MAX_ITEMS; i++) {
                if (items[i].active && abs(px - items[i].x) < 9 && abs(py - items[i].y) < 9) {
                    if (items[i].type == 0) { wood++; play3008Sfx("pickup", 1100, 30); }
                    else { hunger = min(100, hunger + 25); hp = min(100, hp + 10); play3008Sfx("eat", 1300, 40); }
                    items[i].active = false; fullRedraw = true;
                }
            }
            if (isNight) {
                float eSpeed = 0.75f + (dayCount * 0.12f);
                for (int i = 0; i < MAX_ENEMIES; i++) {
                    if (!enemies[i].active) continue;
                    enemies[i].oldX = enemies[i].x; enemies[i].oldY = enemies[i].y;
                    float dx = px - enemies[i].x, dy = py - enemies[i].y, dist = sqrt(dx * dx + dy * dy);
                    if (dist > 1.0f) {
                        float nextX = enemies[i].x + (dx / dist) * eSpeed, nextY = enemies[i].y + (dy / dist) * eSpeed;
                        bool hitWall = false;
                        for (int w = 0; w < MAX_WALLS; w++) {
                            if (walls[w].active && abs(nextX - walls[w].x) < 9 && abs(nextY - walls[w].y) < 9) {
                                hitWall = true;
                                if (--walls[w].type <= 0) { walls[w].active = false; play3008Sfx("wall_break", 150, 80); fullRedraw = true; }
                                break;
                            }
                        }
                        if (!hitWall) { enemies[i].x = nextX; enemies[i].y = nextY; }
                    }
                    if (dist < 8.0f && cycleTick % 20 == 0) {
                        hp -= (8 + dayCount * 2); play3008Sfx("hurt", 240, 60);
                        tft.drawRect(0, 14, tftWidth, tftHeight - 25, C_RED);
                    }
                }
            }
            if (hp <= 0) { hp = 0; gState = STATE_3008_OVER; show3008GameOver(); continue; }
            if (fullRedraw) { drawWorldStatic(); fullRedraw = false; }
            else {
                if ((int)oldPx != (int)px || (int)oldPy != (int)py) eraseEntityBox((int)oldPx, (int)oldPy, 8, 10);
                if (isNight) {
                    for (int i = 0; i < MAX_ENEMIES; i++) {
                        if (enemies[i].active) { eraseEntityBox((int)enemies[i].oldX, (int)enemies[i].oldY, 9, 12); drawStaffEnemy((int)enemies[i].x, (int)enemies[i].y); }
                    }
                }
            }
            drawPlayer((int)px, (int)py); updateHUD3008(false);
        } else if (gState == STATE_3008_OVER) {
            if (check(SelPress)) { play3008Sfx("build", 900, 50); reset3008Game(); }
        }
        vTaskDelay(pdMS_TO_TICKS(16));
    }
    delay(150);
}
