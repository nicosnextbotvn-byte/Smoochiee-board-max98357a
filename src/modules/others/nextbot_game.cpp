#include "nextbot_game.h"
#include "core/display.h"
#include "core/mykeyboard.h"
#include "modules/others/audio.h"
#include <SD.h>
#include <globals.h>
#include <math.h>

#define NB_BLACK 0x0000
#define NB_WHITE 0xFFFF
#define NB_RED 0xF800
#define NB_DARKRED 0x5800
#define NB_GREEN 0x07E0
#define NB_BLUE 0x0295
#define NB_CYAN 0x07FF
#define NB_YELLOW 0xFFE0
#define NB_ORANGE 0xFD20
#define NB_WOOD 0xA340
#define NB_BROWN 0x8200
#define NB_GRAY 0x6B4D
#define NB_DARKGRAY 0x2104
#define NB_CREAM 0xDF19
#define NB_OLDPOSTER 0xCE52
#define MAP_SIZE 64
#define MAX_BOTS 4
#define MAX_PLAYERS 3

static uint8_t worldMap[3][MAP_SIZE][MAP_SIZE];
static uint16_t botTex[MAX_BOTS][32 * 32];
static bool botTexLoaded[MAX_BOTS] = {false, false, false, false};

struct Nextbot { float x, y; int type; float speed; int floor; };
struct BotPlayer { float x, y; int floor; uint16_t shirtCol; unsigned long respawnTime; bool alive; int dir; float jumpZ; int fixTimer; };
static BotPlayer allies[MAX_PLAYERS];
enum NbState { NB_START, NB_SETTINGS, NB_PLAY, NB_JUMPSCARE, NB_OVER };
static TFT_eSPI nbHost = TFT_eSPI();
static TFT_eSprite spr = TFT_eSprite(&nbHost);
static bool sprReady = false, inSafeZone = false, flashlightOn = false, blackout = false, jumpscareEnabled = true;
static NbState nbState = NB_START;
static int currentFloor = 0, fixedBoxes = 0, menuIdx = 0, setIdx = 0, killerType = 0;
static unsigned long jumpscareStart = 0, lastBlackoutRoll = 0;
static float posX = 2.5f, posY = 2.5f, dirX = 1.0f, dirY = 0.0f, planeX = 0.0f, planeY = 0.66f, jumpZ = 0.0f, jumpVel = 0.0f, playerZ = 0.0f;
static int bhopCombo = 0, surviveSec = 0, escHoldProg = 0, repairProg = 0, lookObj = 0, lookMX = -1, lookMY = -1;
static unsigned long landTime = 0, startTime = 0, nextBlackoutTime = 0;
static Nextbot bots[MAX_BOTS];
static float zBuffer[320];
static uint32_t rngState = 0x12345678;

static inline uint32_t fastRand() {
    uint32_t x = rngState; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return rngState = x;
}
static bool nbLeft()  { return check(PrevPress) || (digitalRead(39) == LOW); }
static bool nbRight() { return check(NextPress) || (digitalRead(38) == LOW); }
static bool nbUp()    { return check(UpPress)   || (digitalRead(41) == LOW); }
static bool nbDown()  { return check(DownPress) || (digitalRead(40) == LOW); }
static bool nbOk()    {
    if (SelPress) return true;
    #if defined(SEL_BTN)
    if (SEL_BTN >= 0 && digitalRead(SEL_BTN) == LOW) return true;
    #endif
    return (digitalRead(0) == LOW);
}
static bool nbEsc()   {
    #if defined(ESC_BTN)
    if (ESC_BTN > 0 && digitalRead(ESC_BTN) == LOW) return true;
    #endif
    return check(EscPress);
}
static void nbSfx(const char* name, unsigned int freq, unsigned long dur) {
    if (!bruceConfig.soundEnabled) return;
    String p = "/nextbot_sfx/" + String(name) + ".mp3";
    if (SD.exists(p)) { stopAudioPlayback(); playAudioFile(&SD, p, PLAYBACK_ASYNC); return; }
    if (freq > 0) _tone(freq, dur, PLAYBACK_ASYNC);
}
static void loadBotImagesFromSD() {
    for (int i = 0; i < MAX_BOTS; i++) {
        String path = "/nextbot_img/bot" + String(i) + ".bin";
        if (SD.exists(path)) {
            File f = SD.open(path, FILE_READ);
            if (f && f.size() >= 2048) { f.read((uint8_t*)botTex[i], 2048); botTexLoaded[i] = true; }
            if (f) f.close();
        }
    }
}
static void buildDualFloorMap() {
    memset(worldMap, 0, sizeof(worldMap));
    for (int f = 0; f < 2; f++) for (int i = 0; i < MAP_SIZE; i++) {
        worldMap[f][0][i] = worldMap[f][MAP_SIZE - 1][i] = (i % 7 == 3) ? 16 : 1;
        worldMap[f][i][0] = worldMap[f][i][MAP_SIZE - 1] = (i % 7 == 4) ? 16 : 1;
    }
    for (int r = 6; r < MAP_SIZE - 6; r += 6) for (int c = 6; c < MAP_SIZE - 6; c += 6) worldMap[0][r][c] = 3;
    for (int r = 6; r < MAP_SIZE - 8; r += 6) for (int c = 8; c < MAP_SIZE - 9; c += 6) {
        if ((r + c) % 12 == 0) { worldMap[0][r][c] = 19; continue; }
        worldMap[0][r][c] = 2; worldMap[0][r][c + 1] = 2;
    }
    for (int r = 10; r < 50; r += 10) {
        worldMap[0][r][2] = 18; worldMap[0][r + 2][2] = 17;
        worldMap[0][r][MAP_SIZE - 3] = 20; worldMap[0][r + 1][MAP_SIZE - 3] = 21;
    }
    for (int c = 10; c < 52; c += 8) { worldMap[0][28][c] = 19; worldMap[0][34][c] = 19; }
    for (int r = 10; r < MAP_SIZE - 10; r++) { worldMap[1][r][20] = (r % 6 == 2) ? 16 : 1; worldMap[1][r][43] = (r % 6 == 4) ? 16 : 1; }
    for (int c = 1; c < MAP_SIZE - 1; c++) if (c < 20 || c > 43) { worldMap[1][24][c] = 1; worldMap[1][42][c] = 1; }
    worldMap[1][16][20] = worldMap[1][17][20] = 12; worldMap[1][32][20] = worldMap[1][33][20] = 12; worldMap[1][50][20] = worldMap[1][51][20] = 12;
    worldMap[1][16][43] = worldMap[1][17][43] = 12; worldMap[1][32][43] = worldMap[1][33][43] = 12; worldMap[1][50][43] = worldMap[1][51][43] = 12;
    for (int r = 12; r < 22; r += 4) { worldMap[1][r][8] = worldMap[1][r][9] = 13; worldMap[1][r][54] = worldMap[1][r][55] = 13; }
    for (int r = 26; r < 38; r += 4) { worldMap[1][r][8] = worldMap[1][r][9] = 14; worldMap[1][r][54] = worldMap[1][r][55] = 14; }
    for (int r = 44; r < 54; r += 4) { worldMap[1][r][8] = worldMap[1][r][9] = 15; worldMap[1][r][54] = worldMap[1][r][55] = 15; worldMap[1][r][14] = 25; worldMap[1][r][49] = 25; }
    for (int r = 12; r < MAP_SIZE - 12; r += 6) {
        worldMap[1][r][25] = worldMap[1][r][38] = 3; worldMap[1][r][27] = 22; worldMap[1][r][36] = 22;
        worldMap[1][r + 2][31] = 17; worldMap[1][r + 2][32] = 17; worldMap[1][r + 2][29] = 23;
        if (r % 12 == 0) { worldMap[1][r + 4][31] = 24; worldMap[1][r + 4][32] = 18; }
    }
    for (int r = 52; r <= 57; r++) {
        for (int c = 30; c <= 33; c++) { worldMap[0][r][c] = 10; worldMap[1][r][c] = 10; }
        worldMap[0][r][29] = worldMap[0][r][34] = 3; worldMap[1][r][29] = worldMap[1][r][34] = 3;
    }
    for (int r = 1; r < 5; r++) for (int c = 1; c < 5; c++) worldMap[0][r][c] = (r == 4 || c == 4) ? 1 : 4;
    worldMap[0][4][2] = 6;
    for (int r = 1; r < 5; r++) for (int c = MAP_SIZE - 5; c < MAP_SIZE - 1; c++) worldMap[1][r][c] = (r == 4 || c == MAP_SIZE - 5) ? 1 : 4;
    worldMap[1][4][MAP_SIZE - 3] = 6;
    worldMap[0][12][18] = 8; worldMap[0][36][12] = 8; worldMap[1][20][31] = 8;
    for (int r = 0; r < MAP_SIZE; r++) for (int c = 0; c < MAP_SIZE; c++) {
        if (r == 0 || r == MAP_SIZE - 1 || c == 0 || c == MAP_SIZE - 1) worldMap[2][r][c] = 26;
        else if ((r % 6 == 0 && c % 4 != 0) || (c % 6 == 0 && r % 4 != 0)) worldMap[2][r][c] = 26;
        else if (r % 8 == 3 && c % 8 == 3) worldMap[2][r][c] = 27;
    }
    // Chi phu Safe Zone (4) o ben trong cac phong kin, khong tran ra hanh lang
    for (int fl = 0; fl < 2; fl++) {
        for (int r = 2; r < MAP_SIZE - 2; r++) for (int c = 2; c < MAP_SIZE - 2; c++) {
            if (worldMap[fl][r][c] == 6 || worldMap[fl][r][c] == 7) {
                int inR = r, inC = c;
                if (worldMap[fl][r - 1][c] == 0 && worldMap[fl][r + 1][c] == 0) {
                    int wN = 0, wS = 0;
                    for (int k = 1; k <= 6; k++) { if (r - k >= 0 && worldMap[fl][r - k][c] > 0) wN++; if (r + k < MAP_SIZE && worldMap[fl][r + k][c] > 0) wS++; }
                    inR = (wN > wS) ? (r - 1) : (r + 1);
                } else if (worldMap[fl][r][c - 1] == 0 && worldMap[fl][r][c + 1] == 0) {
                    int wW = 0, wE = 0;
                    for (int k = 1; k <= 6; k++) { if (c - k >= 0 && worldMap[fl][r][c - k] > 0) wW++; if (c + k < MAP_SIZE && worldMap[fl][r][c + k] > 0) wE++; }
                    inC = (wW > wE) ? (c - 1) : (c + 1);
                }
                for (int dr = -3; dr <= 3; dr++) for (int dc = -3; dc <= 3; dc++) {
                    int nr = inR + dr, nc = inC + dc;
                    if (nr > 0 && nr < MAP_SIZE - 1 && nc > 0 && nc < MAP_SIZE - 1 && worldMap[fl][nr][nc] == 0) {
                        bool blocked = false;
                        for (int sr = min(inR, nr); sr <= max(inR, nr); sr++) if (worldMap[fl][sr][inC] != 0 && worldMap[fl][sr][inC] != 4) blocked = true;
                        for (int sc = min(inC, nc); sc <= max(inC, nc); sc++) if (worldMap[fl][nr][sc] != 0 && worldMap[fl][nr][sc] != 4) blocked = true;
                        if (!blocked) worldMap[fl][nr][nc] = 4;
                    }
                }
            }
        }
    }
}
static uint16_t shadeCol(uint16_t col, float d, bool dark, float normX, float normY) {
    if (d >= 8.5f) return NB_BLACK;
    float f = 0.0f;
    float nx = normX * 1.45f; // Can ty le man hinh ngang de vong den tron deu
    float rSq = nx * nx + normY * normY;
    if (!blackout) {
        f = (1.0f - d * 0.11f);
        if (flashlightOn && rSq < 0.42f) f += (rSq < 0.14f) ? 0.45f : 0.22f; // 2 vong tron dong tam
    } else {
        if (flashlightOn && rSq < 0.48f) {
            float ring = (rSq < 0.16f) ? 1.45f : (0.85f * (1.0f - (rSq - 0.16f) / 0.32f));
            f = ring * (1.0f - d * 0.115f);
        } else f = 0.05f * (1.0f - d * 0.11f);
    }
    if (dark) f *= 0.78f;
    f = constrain(f, 0.0f, 1.0f);
    uint8_t r = (uint8_t)(((col >> 11) & 0x1F) * f);
    uint8_t g = (uint8_t)(((col >> 5) & 0x3F) * f);
    uint8_t b = (uint8_t)((col & 0x1F) * f);
    return (r << 11) | (g << 5) | b;
}
static void drawBot(int t, int x0, int y0, int w, int h, float dist, float scX) {
    if (w < 3 || h < 3) return;
    int sX = max(0, x0), eX = min((int)tftWidth, x0 + w);
    int sY = max(0, y0), eY = min((int)tftHeight - 12, y0 + h);
    float normX = (2.0f * scX / (float)tftWidth) - 1.0f;
    if (botTexLoaded[t]) {
        for (int px = sX; px < eX; px++) {
            if (dist >= zBuffer[px]) continue;
            float colNormX = (2.0f * px / (float)tftWidth) - 1.0f;
            int tx = ((px - x0) * 32) / w;
            for (int py = sY; py < eY; py++) {
                int ty = ((py - y0) * 32) / h;
                uint16_t col = botTex[t][ty * 32 + tx]; col = (col >> 8) | (col << 8);
                bool isTransparent = (col == 0x0000) || (((col >> 11) & 0x1F) >= 28 && ((col >> 5) & 0x3F) >= 56 && (col & 0x1F) >= 28);
                if (!isTransparent) spr.drawPixel(px, py, shadeCol(col, dist, false, colNormX, 0.0f));
            }
        }
        return;
    }
    int midX = constrain(x0 + w / 2, 0, tftWidth - 1);
    if (dist >= zBuffer[midX] || eY <= sY) return;
    uint16_t bg = (t == 0) ? 0x18E3 : (t == 1) ? NB_DARKRED : (t == 2) ? NB_BLUE : NB_WHITE;
    spr.fillRect(sX, sY, eX - sX, eY - sY, shadeCol(bg, dist, false, normX, 0.0f));
}
static void drawChaseStatic(float dist, int vH) {
    if (nbState != NB_PLAY || inSafeZone || dist >= 8.5f) return;
    float intensity = constrain((8.5f - dist) / 7.8f, 0.0f, 1.0f);
    int specks = (int)(intensity * intensity * 240.0f) + 12;
    for (int i = 0; i < specks; i++) {
        uint32_t r = fastRand();
        int nx = r % (tftWidth - 4), ny = (r >> 9) % vH, len = 1 + ((r >> 18) & 0x03);
        uint8_t tone = (r >> 21) & 0x03;
        spr.drawFastHLine(nx, ny, len, (tone == 0) ? NB_WHITE : (tone == 1) ? 0xAD55 : (tone == 2) ? NB_GRAY : NB_BLACK);
    }
    if (dist < 4.2f) {
        int bars = (dist < 2.2f) ? 3 : 1;
        for (int b = 0; b < bars; b++) {
            uint32_t r = fastRand();
            int by = r % (vH - 2), bx = (r >> 8) % (tftWidth / 2), bw = 20 + ((r >> 16) % (tftWidth / 2));
            if (bx + bw > tftWidth) bw = tftWidth - bx;
            spr.drawFastHLine(bx, by, bw, (r & 1) ? NB_WHITE : NB_DARKGRAY);
            if (dist < 2.4f) spr.drawFastHLine(max(0, bx - 6), min(vH - 1, by + 1), bw, NB_RED);
        }
    }
    if (dist < 2.3f && ((millis() / 75) % 2 == 0)) { spr.drawRect(0, 0, tftWidth, vH, NB_RED); spr.drawRect(1, 1, tftWidth - 2, vH - 2, NB_DARKRED); }
}
static void drawAlly(int idx, int scX, int sH, float dist, int pOff, int vH) {
    if (sH < 4) return;
    int w = max(3, sH / 2), x0 = scX - w / 2, y0 = vH / 2 - sH / 2 + pOff - (int)(allies[idx].jumpZ * 26.0f);
    int midX = constrain(scX, 0, tftWidth - 1);
    if (dist >= zBuffer[midX]) return;
    int sX = max(0, x0), eX = min((int)tftWidth, x0 + w), sY = max(0, y0), eY = min(vH, y0 + sH);
    if (eX <= sX || eY <= sY) return;
    float normX = (2.0f * scX / (float)tftWidth) - 1.0f;
    int headH = max(2, sH / 4), bodyH = max(2, (sH * 2) / 5);
    spr.fillRect(sX, sY, eX - sX, min(headH, eY - sY), shadeCol(0xFD55, dist, false, normX, 0.0f));
    int by = sY + headH;
    if (by < eY) spr.fillRect(sX, by, eX - sX, min(bodyH, eY - by), shadeCol(allies[idx].shirtCol, dist, false, normX, 0.0f));
    int ly = by + bodyH;
    if (ly < eY) spr.fillRect(sX, ly, eX - sX, eY - ly, shadeCol(0x2104, dist, false, normX, 0.0f));
    if (blackout && sH > 8) spr.fillCircle(scX, by + bodyH / 2, max(2, sH / 6), NB_YELLOW);
    if (allies[idx].fixTimer > 0 && ((millis() / 80) % 2 == 0)) spr.fillCircle(scX, by, max(2, sH / 5), NB_YELLOW);
}

static void resetNb() {
    fixedBoxes = 0; blackout = false; flashlightOn = false; repairProg = 0;
    buildDualFloorMap(); nbState = NB_PLAY;
    int spawnRoom = random(2);
    if (spawnRoom == 0) { currentFloor = 0; playerZ = 0.0f; posX = 2.5f; posY = 2.5f; }
    else { currentFloor = 1; playerZ = 1.0f; posX = 2.5f; posY = MAP_SIZE - 3.5f; }
    dirX = 1.0f; dirY = 0.0f; planeX = 0.0f; planeY = 0.66f;
    jumpZ = 0; jumpVel = 0; bhopCombo = 0; startTime = millis(); nextBlackoutTime = startTime + 40000; surviveSec = 0;
    bots[0] = {58.5f, 58.5f, 0, 0.085f, 0}; bots[1] = {58.5f, 8.5f, 1, 0.092f, 0};
    bots[2] = {8.5f, 58.5f, 2, 0.108f, 1};  bots[3] = {32.5f, 32.5f, 3, 0.088f, 1};
    allies[0] = {2.5f, 2.5f, 0, NB_RED, 0, true, 0, 0.0f, 0};
    allies[1] = {2.5f, MAP_SIZE - 3.5f, 1, NB_GREEN, 0, true, 2, 0.0f, 0};
    allies[2] = {31.5f, 35.5f, 1, NB_YELLOW, 0, true, 1, 0.0f, 0};
}
static void render3D() {
    int vH = tftHeight - 12;
    float minD = 99.0f;
    for (int i = 0; i < MAX_BOTS; i++) if (bots[i].floor == currentFloor) {
        float d = sqrtf((posX - bots[i].x) * (posX - bots[i].x) + (posY - bots[i].y) * (posY - bots[i].y));
        if (d < minD) minD = d;
    }
    int shakeY = (nbState == NB_PLAY && !inSafeZone && minD < 3.2f) ? ((int)(fastRand() % 5) - 2) : 0;
    int pOff = (int)((jumpZ + (playerZ - currentFloor) * 0.6f) * 28.0f) + shakeY;
    int hor = constrain(vH / 2 + pOff, 0, vH);

    float rDX0 = dirX - planeX, rDY0 = dirY - planeY, rDX1 = dirX + planeX, rDY1 = dirY + planeY;
    for (int y = 0; y < hor; y += 2) {
        int p = hor - y; if (p <= 0) p = 1;
        float rD = (0.5f * vH) / p;
        if (rD >= 8.5f) { spr.fillRect(0, y, tftWidth, 2, NB_BLACK); continue; }
        float nY = (2.0f * y / (float)vH) - 1.0f;
        float stX = rD * (rDX1 - rDX0) / tftWidth, stY = rD * (rDY1 - rDY0) / tftWidth;
        float wx = posX + rD * rDX0, wy = posY + rD * rDY0;
        for (int x = 0; x < tftWidth; x += 4) {
            int cx = (int)wx, cy = (int)wy; float fx = wx - cx, fy = wy - cy;
            bool lamp = !blackout && (cx % 4 == 2) && (cy % 4 == 2) && (fx > 0.2f && fx < 0.8f) && (fy > 0.4f && fy < 0.6f);
            uint16_t col = lamp ? ((currentFloor == 1) ? NB_CREAM : NB_WHITE) : ((currentFloor == 2) ? 0x9C60 : ((currentFloor == 0) ? (blackout ? 0x0841 : 0x18E3) : (blackout ? 0x1082 : ((cx % 8 == 0) ? 0x9CD3 : 0xCE59))));
            spr.fillRect(x, y, 4, 2, shadeCol(col, rD, blackout, (2.0f * x / tftWidth) - 1.0f, nY));
            wx += stX * 4; wy += stY * 4;
        }
    }
    for (int y = max(0, hor); y < vH; y += 2) {
        int p = y - hor; if (p <= 0) p = 1;
        float rD = (0.5f * vH) / p;
        if (rD >= 8.5f) { spr.fillRect(0, y, tftWidth, 2, NB_BLACK); continue; }
        float nY = (2.0f * y / (float)vH) - 1.0f;
        float stX = rD * (rDX1 - rDX0) / tftWidth, stY = rD * (rDY1 - rDY0) / tftWidth;
        float wx = posX + rD * rDX0, wy = posY + rD * rDY0;
        for (int x = 0; x < tftWidth; x += 4) {
            int cx = (int)wx, cy = (int)wy; float fx = wx - cx, fy = wy - cy; uint16_t col;
            if (currentFloor == 2) col = 0x7360;
            else if (currentFloor == 0) {
                uint8_t h = (uint8_t)((cx * 37 + cy * 91) ^ (cx * 13));
                col = ((h & 15) < 3 && fx > 0.15f && fx < 0.85f && fy > 0.15f && fy < 0.85f) ? 0x1926 : 0x4A69;
            } else {
                uint8_t h = (uint8_t)((cx * 73 + cy * 151) ^ (cx * 19));
                if (((h & 31) == 7) && fx > 0.25f && fx < 0.75f && fy > 0.25f && fy < 0.75f) col = ((int)(fx * 10 + fy * 10) % 2) ? 0x62CA : NB_CREAM;
                else if (fx < 0.05f || fy < 0.05f) col = 0x6B4D;
                else col = (h % 3 == 0) ? 0xAD55 : ((h % 3 == 1) ? 0x9492 : 0xBDF7);
            }
            spr.fillRect(x, y, 4, 2, shadeCol(col, rD, blackout, (2.0f * x / tftWidth) - 1.0f, nY));
            wx += stX * 4; wy += stY * 4;
        }
    }


    lookObj = 0; lookMX = -1; lookMY = -1;
    for (int x = 0; x < tftWidth; x += 2) {
        float camX = 2.0f * x / (float)tftWidth - 1.0f, rDX = dirX + planeX * camX, rDY = dirY + planeY * camX;
        int mX = (int)posX, mY = (int)posY, stX = (rDX < 0) ? -1 : 1, stY = (rDY < 0) ? -1 : 1, hit = 0, side = 0;
        float dDX = (rDX == 0) ? 1e30f : fabsf(1.0f / rDX), dDY = (rDY == 0) ? 1e30f : fabsf(1.0f / rDY);
        float sDX = (rDX < 0) ? (posX - mX) * dDX : (mX + 1.0f - posX) * dDX, sDY = (rDY < 0) ? (posY - mY) * dDY : (mY + 1.0f - posY) * dDY;
        int steps = 0, rampHit = 0; float rampDist = 0, rampFrac = 0;
        while (!hit && steps < 12) {
            if (sDX < sDY) { sDX += dDX; mX += stX; side = 0; } else { sDY += dDY; mY += stY; side = 1; }
            if (mX < 0 || mX >= MAP_SIZE || mY < 0 || mY >= MAP_SIZE) { hit = 1; break; }
            uint8_t cell = worldMap[currentFloor][mX][mY];
            if (cell == 10 && !rampHit) { rampHit = 1; rampDist = max(0.1f, (side == 0) ? (sDX - dDX) : (sDY - dDY)); rampFrac = constrain((mX - 52.0f) / 5.0f, 0.1f, 1.0f); if (currentFloor == 1) rampFrac = 1.0f - rampFrac; }
            if (cell == 12) { if (sqrtf((posX - mX - 0.5f) * (posX - mX - 0.5f) + (posY - mY - 0.5f) * (posY - mY - 0.5f)) >= 2.6f) hit = 12; }
            else if (cell != 0 && cell != 4 && cell != 7 && cell != 10) hit = cell;
            if (x == tftWidth / 2 && cell == 7 && (sDX < 2.2f || sDY < 2.2f)) { lookObj = 7; lookMX = mX; lookMY = mY; }
            steps++;
        }
        float dist = max(0.1f, (side == 0) ? (sDX - dDX) : (sDY - dDY)); zBuffer[x] = zBuffer[x + 1] = dist;
        if (x == tftWidth / 2 && dist < 2.3f && (hit == 6 || hit == 8)) { lookObj = hit; lookMX = mX; lookMY = mY; }
        if (!hit && !rampHit) continue;
        if (hit) {
            float wX = (side == 0) ? (posY + dist * rDY) : (posX + dist * rDX); wX -= floorf(wX);
            int tx = (int)(wX * 16.0f), lH = (int)((vH * 1.35f) / dist), dS = max(0, -lH / 2 + vH / 2 + pOff), dE = min(vH - 1, lH / 2 + vH / 2 + pOff), len = dE - dS;
            if (len > 0) {
                uint16_t bc = NB_GRAY;
                if (hit == 1 || hit == 16) bc = (currentFloor == 0) ? ((tx == 0 || tx == 8) ? 0x39E7 : 0x5AEB) : ((tx == 0 || tx == 8) ? 0xAD55 : NB_CREAM);
                else if (hit == 3) bc = (tx == 0 || tx == 15) ? 0x4208 : 0x8410;
                else if (hit == 6) bc = (tx == 12) ? NB_YELLOW : NB_GREEN;
                else if (hit == 8) bc = ((tx >= 5 && tx <= 10)) ? (blackout ? NB_RED : NB_CYAN) : NB_DARKGRAY;
                else if (hit == 9) bc = ((tx >= 5 && tx <= 10)) ? NB_GREEN : NB_DARKGRAY;
                else if (hit == 12) bc = (tx == 0 || tx == 7 || tx == 8 || tx == 15) ? NB_WHITE : NB_CYAN;
                else if (hit == 13) bc = (tx % 4 < 2) ? NB_GREEN : NB_WHITE;
                else if (hit == 14) bc = (tx >= 4 && tx <= 11) ? NB_CYAN : 0x780F;
                else if (hit == 15) bc = ((tx / 2) % 2 == 0) ? NB_ORANGE : NB_WHITE;
                else if (hit == 17) bc = (tx == 1 || tx == 14) ? NB_DARKGRAY : NB_WOOD;
                else if (hit == 18) bc = (tx >= 4 && tx <= 11) ? NB_CYAN : NB_RED;
                else if (hit == 19) bc = ((tx / 3) % 2 == 0) ? NB_ORANGE : NB_WHITE;
                else if (hit == 20) bc = (tx == 0 || tx == 15 || tx == 7) ? NB_BROWN : NB_WOOD;
                else if (hit == 21) bc = (tx >= 5 && tx <= 10) ? NB_DARKGRAY : NB_YELLOW;
                else if (hit == 22) bc = (tx >= 3 && tx <= 12) ? NB_GREEN : NB_BROWN;
                else if (hit == 23) bc = (tx >= 5 && tx <= 10) ? NB_BLACK : NB_GRAY;
                else if (hit == 24) bc = (tx == 0 || tx == 15) ? NB_DARKGRAY : ((tx >= 3 && tx <= 12) ? NB_CYAN : NB_WHITE);
                else if (hit == 25) bc = (tx == 7 || tx == 8) ? NB_DARKGRAY : NB_CREAM;
                else if (hit == 26 || hit == 27) bc = (tx % 4 == 0) ? 0xAD20 : 0xCE40;
                else if (hit == 28) bc = ((millis() / 90) % 2 == 0) ? NB_BLACK : NB_CYAN;
                else if (hit == 2) { uint16_t cc[4] = {NB_BLUE, NB_RED, NB_YELLOW, NB_CREAM}; bc = (currentFloor == 0) ? ((tx >= 4 && tx <= 11) ? 0x18E3 : cc[(mX + mY) & 3]) : ((tx % 4 == 0) ? NB_BROWN : NB_WOOD); }
                if (flashlightOn) {
                    for (int wy = dS; wy < dE; wy += 6) {
                        int segH = min(6, dE - wy);
                        spr.fillRect(x, wy, 2, segH, shadeCol(bc, dist, side == 1, camX, (2.0f * (wy + segH / 2) / vH) - 1.0f));
                    }
                } else spr.fillRect(x, dS, 2, len, shadeCol(bc, dist, side == 1, camX, 0.0f));
                if (hit == 3 && len > 6) { int bY = dS + (len * 2) / 3; spr.fillRect(x, bY, 2, dE - bY, shadeCol((tx % 4 < 2) ? NB_YELLOW : 0x18E3, dist, side == 1, camX, 0.0f)); }
                if (hit == 16 && tx >= 4 && tx <= 11 && len > 10) spr.fillRect(x, dS + len / 4, 2, len / 2, shadeCol((tx == 4 || tx == 11) ? NB_BROWN : ((tx == 7 || tx == 8) ? NB_DARKRED : NB_OLDPOSTER), dist, side == 1, camX, 0.0f));
                if ((hit == 2 || hit == 17 || hit == 19 || hit == 22 || hit == 23 || hit == 25) && len > 6) { int cr = (hit == 2 || hit == 22) ? 2 : 3; spr.fillRect(x, dS, 2, (len * (cr - 1)) / cr, blackout ? 0x0841 : (currentFloor == 0 ? 0x2945 : 0x31A6)); }
                if (dist < 2.3f && (hit == 6 || (hit == 8 && blackout)) && mX == lookMX && mY == lookMY) { uint16_t gl = (hit == 8) ? NB_YELLOW : NB_WHITE; if (tx == 0 || tx == 15) spr.fillRect(x, dS, 2, len, gl); spr.drawFastHLine(x, dS, 2, gl); spr.drawFastHLine(x, dE, 2, gl); }
            }
        }
        if (rampHit && (!hit || rampDist < dist)) {
            int rLH = (int)(vH / rampDist), rB = min(vH - 1, rLH / 2 + vH / 2 + pOff), rT = max(0, rB - max(4, (int)(rLH * rampFrac)));
            if (rB - rT > 0) { spr.fillRect(x, rT, 2, rB - rT, shadeCol(0x3186, rampDist, side == 1, camX, 0.0f)); spr.fillRect(x, rT, 2, 2, shadeCol((currentFloor == 0) ? NB_CYAN : NB_ORANGE, rampDist, false, camX, 0.0f)); }
        }
    }
    int ord[MAX_BOTS] = {0, 1, 2, 3}; float dSq[MAX_BOTS];
    for (int i = 0; i < MAX_BOTS; i++) { dSq[i] = (bots[i].floor == currentFloor) ? ((posX - bots[i].x) * (posX - bots[i].x) + (posY - bots[i].y) * (posY - bots[i].y)) : 9999.0f; float d = sqrtf(dSq[i]); if (d < minD) minD = d; }
    for (int i = 0; i < MAX_BOTS - 1; i++) for (int j = i + 1; j < MAX_BOTS; j++) if (dSq[ord[i]] < dSq[ord[j]]) { int t = ord[i]; ord[i] = ord[j]; ord[j] = t; }
    for (int i = 0; i < MAX_BOTS; i++) {
        int id = ord[i]; if (bots[id].floor != currentFloor) continue;
        float sx = bots[id].x - posX, sy = bots[id].y - posY, inv = 1.0f / (planeX * dirY - dirX * planeY), tx = inv * (dirY * sx - dirX * sy), ty = inv * (-planeY * sx + planeX * sy);
        if (ty > 0.15f && ty < 8.5f) { int scX = (int)((tftWidth / 2) * (1 + tx / ty)), sH = abs((int)(vH / ty)); drawBot(bots[id].type, scX - sH / 2, vH / 2 - sH / 2 + pOff, sH, sH, ty, (float)scX); }
    }
    for (int i = 0; i < MAX_PLAYERS; i++) {
        if (!allies[i].alive || allies[i].floor != currentFloor) continue;
        float sx = allies[i].x - posX, sy = allies[i].y - posY, inv = 1.0f / (planeX * dirY - dirX * planeY), tx = inv * (dirY * sx - dirX * sy), ty = inv * (-planeY * sx + planeX * sy);
        if (ty > 0.2f && ty < 8.5f) { int scX = (int)((tftWidth / 2) * (1 + tx / ty)), sH = abs((int)(vH / ty)); drawAlly(i, scX, sH, ty, pOff, vH); }
    }
    drawChaseStatic(minD, vH);
    int cx = tftWidth / 2, cy = vH / 2; spr.drawFastHLine(cx - 4, cy, 9, flashlightOn ? NB_WHITE : NB_GRAY); spr.drawFastVLine(cx, cy - 4, 9, flashlightOn ? NB_WHITE : NB_GRAY);
    if (repairProg > 0) { int bw = 80, bx = cx - 40, by = cy - 16; spr.drawRect(bx - 2, by - 2, bw + 4, 14, NB_WHITE); spr.fillRect(bx, by, (bw * repairProg) / 100, 10, NB_YELLOW); spr.setTextColor(NB_WHITE); spr.setCursor(bx + 6, by + 16); spr.printf("SUA HOP %d/3...", fixedBoxes + 1); }
    else if (lookObj == 6 || lookObj == 7) { spr.setTextColor(NB_WHITE); spr.setCursor(cx - 42, vH - 12); spr.print("[DUOI]: MO/DONG CUA"); }
    else if (lookObj == 8 && blackout) { spr.setTextColor(NB_YELLOW); spr.setCursor(cx - 45, vH - 12); spr.print("[GIU DUOI]: SUA DIEN"); }

    int mmX = tftWidth - 35, mmY = 3; spr.fillRect(mmX - 1, mmY - 1, 34, 34, NB_BLACK); spr.drawRect(mmX - 1, mmY - 1, 34, 34, NB_GRAY);
    for (int r = 0; r < MAP_SIZE; r += 2) for (int c = 0; c < MAP_SIZE; c += 2) {
        uint8_t cell = worldMap[currentFloor][r][c];
        if (cell) spr.drawPixel(mmX + c / 2, mmY + r / 2, (cell == 4 || cell == 6 || cell == 7 || cell == 22) ? NB_GREEN : (cell == 8) ? NB_RED : (cell == 10 || cell == 12 || cell == 28) ? NB_CYAN : (cell == 2 || cell == 21) ? NB_BLUE : NB_WOOD);
    }
    spr.fillRect(mmX + (int)posY / 2, mmY + (int)posX / 2, 2, 2, NB_YELLOW);
    for (int i = 0; i < MAX_PLAYERS; i++) if (allies[i].alive && allies[i].floor == currentFloor) spr.fillRect(mmX + (int)allies[i].y / 2, mmY + (int)allies[i].x / 2, 2, 2, NB_CYAN);
    for (int i = 0; i < MAX_BOTS; i++) if (bots[i].floor == currentFloor) spr.fillRect(mmX + (int)bots[i].y / 2, mmY + (int)bots[i].x / 2, 2, 2, NB_RED);

    spr.fillRect(0, vH, tftWidth, 12, NB_BLACK); spr.setTextSize(1);
    if (currentFloor == 2) { spr.setTextColor(NB_YELLOW, NB_BLACK); spr.setCursor(3, vH + 2); spr.printf("BR %ds", surviveSec); }
    else { spr.setTextColor(NB_WHITE, NB_BLACK); spr.setCursor(3, vH + 2); spr.printf("T%d %ds", currentFloor + 1, surviveSec); }
    spr.setCursor(54, vH + 2);
    if (inSafeZone) { spr.setTextColor(NB_GREEN, NB_BLACK); spr.print("[SAFE ROOM]"); }
    else if (blackout) { spr.setTextColor(NB_RED, NB_BLACK); spr.printf("DIEN:%d/3", fixedBoxes); }
    else if (bhopCombo > 0) { spr.setTextColor(NB_YELLOW, NB_BLACK); spr.printf("BHOP x%d", bhopCombo); }
    else { spr.setTextColor(flashlightOn ? NB_CYAN : NB_GRAY, NB_BLACK); spr.print(flashlightOn ? "DEN:BAT" : "DEN:TAT"); }
    if (escHoldProg > 0) { int bw = tftWidth - 40; spr.fillRect(18, 20, bw + 4, 16, NB_BLACK); spr.drawRect(18, 20, bw + 4, 16, NB_RED); spr.fillRect(20, 22, (bw * escHoldProg) / 100, 12, NB_RED); }
    tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer());
}
static void drawNbMenu() {
    bool oldBo = blackout; blackout = false; render3D(); blackout = oldBo;
    spr.fillRect(0, tftHeight - 12, tftWidth, 12, NB_BLACK);
    spr.fillRect(4, 4, 118, 16, NB_RED);
    spr.setTextSize(1); spr.setTextColor(NB_WHITE, NB_RED);
    spr.setCursor(8, 8); spr.print("NICO'S NEXTBOTS");
    if (nbState == NB_START) {
        const char* items[3] = {"CHOI", "CAI DAT", "THOAT"};
        for (int i = 0; i < 3; i++) {
            int y = 28 + i * 20; bool sel = (menuIdx == i);
            spr.fillRect(6, y - 3, 74, 15, sel ? NB_DARKRED : NB_BLACK);
            spr.drawRect(6, y - 3, 74, 15, sel ? NB_YELLOW : NB_GRAY);
            spr.setTextColor(sel ? NB_YELLOW : NB_WHITE, sel ? NB_DARKRED : NB_BLACK);
            spr.setCursor(12, y); spr.print(items[i]);
        }
    } else if (nbState == NB_SETTINGS) {
        const char* opts[3] = { jumpscareEnabled ? "JUMPSCARE: BAT" : "JUMPSCARE: TAT", bruceConfig.soundEnabled ? "AM THANH: BAT" : "AM THANH: TAT", "< QUAY LAI" };
        for (int i = 0; i < 3; i++) {
            int y = 28 + i * 20; bool sel = (setIdx == i);
            spr.fillRect(6, y - 3, 102, 15, sel ? 0x18E3 : NB_BLACK);
            spr.drawRect(6, y - 3, 102, 15, sel ? NB_YELLOW : NB_GRAY);
            spr.setTextColor(sel ? NB_YELLOW : NB_WHITE, sel ? 0x18E3 : NB_BLACK);
            spr.setCursor(10, y); spr.print(opts[i]);
        }
    }
    tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer());
}
static bool allyCanWalk(int fl, float x, float y) {
    float r = 0.22f;
    int x0 = (int)(x - r), x1 = (int)(x + r), y0 = (int)(y - r), y1 = (int)(y + r);
    if (x0 < 1 || x1 >= MAP_SIZE - 1 || y0 < 1 || y1 >= MAP_SIZE - 1) return false;
    for (int ix = x0; ix <= x1; ix++) for (int iy = y0; iy <= y1; iy++) {
        uint8_t c = worldMap[fl][ix][iy];
        if (c == 6) worldMap[fl][ix][iy] = 7;
        else if (c != 0 && c != 4 && c != 7 && c != 10 && c != 12) return false;
    }
    return true;
}


void nextbot_setup() {
    flashlightOn = false; blackout = false; menuIdx = 0; setIdx = 0;
    if (!sprReady) { spr.setColorDepth(16); spr.createSprite(tftWidth, tftHeight); sprReady = true; }
    loadBotImagesFromSD(); buildDualFloorMap();
    currentFloor = random(2); playerZ = (currentFloor == 1) ? 1.0f : 0.0f;
    posX = (currentFloor == 0) ? 15.5f : 31.5f; posY = (currentFloor == 0) ? 15.5f : 22.5f;
    dirX = 1.0f; dirY = 0.0f; planeX = 0.0f; planeY = 0.66f;
    for (int i = 0; i < MAX_BOTS; i++) bots[i].floor = 2;
    allies[0] = {18.5f, 15.5f, currentFloor, NB_RED, 0, true, 0, 0.0f, 0};
    allies[1] = {31.5f, 26.5f, currentFloor, NB_GREEN, 0, true, 2, 0.0f, 0};
    allies[2] = {20.5f, 18.5f, currentFloor, NB_YELLOW, 0, true, 1, 0.0f, 0};
    nbState = NB_START; drawNbMenu(); nextbot_loop();
}
void nextbot_loop() {
    static unsigned long escStart = 0, lastEsc = 0, lastBeep = 0; static bool escHold = false, upLk = false, dnLk = false;
    static const float dir8X[8] = {1, -1, 0, 0, 0.707f, 0.707f, -0.707f, -0.707f}, dir8Y[8] = {0, 0, 1, -1, 0.707f, -0.707f, 0.707f, -0.707f};
    while (true) {
        unsigned long now = millis();
        if (nbEsc()) { if (!escHold) { escHold = true; escStart = now; } lastEsc = now; }
        if (escHold) {
            if (!nbEsc() && (now - lastEsc > 250)) { escHold = false; escHoldProg = 0; }
            else if ((escHoldProg = min(100, (int)((now - escStart) * 100 / 3000))) >= 100) { escHold = false; escHoldProg = 0; stopAudioPlayback(); returnToMenu = true; break; }
        }
        if (nbState == NB_START || nbState == NB_SETTINGS) {
            if (nbUp() && !upLk) { upLk = true; nbSfx("jump", 700, 20); if (nbState == NB_START) menuIdx = (menuIdx + 2) % 3; else setIdx = (setIdx + 2) % 3; } else if (!nbUp()) upLk = false;
            if (nbDown() && !dnLk) { dnLk = true; nbSfx("jump", 700, 20); if (nbState == NB_START) menuIdx = (menuIdx + 1) % 3; else setIdx = (setIdx + 1) % 3; } else if (!nbDown()) dnLk = false;
            if (check(SelPress)) {
                nbSfx("jump", 950, 35);
                if (nbState == NB_START) {
                    if (menuIdx == 0) { resetNb(); lastBlackoutRoll = millis(); }
                    else if (menuIdx == 1) { nbState = NB_SETTINGS; setIdx = 0; }
                    else { stopAudioPlayback(); returnToMenu = true; break; }
                } else {
                    if (setIdx == 0) jumpscareEnabled = !jumpscareEnabled;
                    else if (setIdx == 1) bruceConfig.soundEnabled = !bruceConfig.soundEnabled;
                    else nbState = NB_START;
                }
            }
            float a = atan2f(dirY, dirX) + 0.015f; dirX = cosf(a); dirY = sinf(a); planeX = -0.66f * dirY; planeY = 0.66f * dirX;
            for (int p = 0; p < MAX_PLAYERS; p++) {
                allies[p].jumpZ = fabsf(sinf((now + p * 300) * 0.008f)) * 0.35f;
                int d = allies[p].dir;
                float nx = allies[p].x + dir8X[d] * 0.05f, ny = allies[p].y + dir8Y[d] * 0.05f;
                if (worldMap[currentFloor][(int)nx][(int)ny] == 0) { allies[p].x = nx; allies[p].y = ny; } else allies[p].dir = fastRand() & 7;
            }
            drawNbMenu(); delay(1); continue;
        }
        if (nbState == NB_JUMPSCARE) {
            unsigned long el = now - jumpscareStart;
            if (el < 1200) {
                bool flash = ((el / 55) % 2 == 0); spr.fillSprite(flash ? NB_RED : NB_BLACK);
                int jx = tftWidth / 2 - 48 + ((int)(fastRand() % 17) - 8), jy = (tftHeight - 96) / 2 + ((int)(fastRand() % 17) - 8);
                bool oldBo = blackout; blackout = false; drawBot(killerType, jx, jy, 96, 96, 0.05f, tftWidth / 2.0f); blackout = oldBo;
                for (int s = 0; s < 40; s++) spr.drawFastHLine(fastRand() % (tftWidth - 10), fastRand() % tftHeight, 8, flash ? NB_WHITE : NB_RED);
                tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer());
            } else {
                nbState = NB_OVER; spr.fillSprite(NB_DARKRED);
                spr.setTextColor(NB_WHITE, NB_DARKRED); spr.setCursor(tftWidth / 2 - 42, tftHeight / 2 - 22); spr.print("BAN DA BI BAT!");
                spr.setTextColor(NB_YELLOW, NB_DARKRED); spr.setCursor(tftWidth / 2 - 48, tftHeight / 2 - 6); spr.printf("SONG SOT: %d GIAY", surviveSec);
                spr.setTextColor(NB_CYAN, NB_DARKRED); spr.setCursor(tftWidth / 2 - 54, tftHeight / 2 + 14); spr.print("OK: Choi lai | DUOI: Menu");
                tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer());
            }
            delay(1); continue;
        }
        if (nbState == NB_OVER) {
            if (check(SelPress)) { nbSfx("jump", 900, 40); resetNb(); lastBlackoutRoll = millis(); }
            else if (nbDown() && !dnLk) { dnLk = true; nbState = NB_START; drawNbMenu(); }
            else if (!nbDown()) dnLk = false;
            delay(1); continue;
        }
        surviveSec = (now - startTime) / 1000;
        if (!blackout && (now - lastBlackoutRoll >= 15000)) {
            lastBlackoutRoll = now;
            if ((fastRand() % 100) < 10) { blackout = true; fixedBoxes = 0; worldMap[0][12][18] = worldMap[0][36][12] = worldMap[1][20][31] = 8; nbSfx("alert", 160, 250); }
        }
        bool dn = nbDown();
        if (dn) {
            if (lookObj == 8 && blackout && lookMX >= 0) {
                repairProg = min(100, repairProg + 3);
                if (repairProg >= 100) { worldMap[currentFloor][lookMX][lookMY] = 9; fixedBoxes++; repairProg = 0; nbSfx("jump", 900 + fixedBoxes * 150, 80); if (fixedBoxes >= 3) { blackout = false; nextBlackoutTime = now + 45000; } }
            } else if (!dnLk) {
                dnLk = true;
                if ((lookObj == 6 || lookObj == 7) && lookMX >= 0) { worldMap[currentFloor][lookMX][lookMY] = (lookObj == 6) ? 7 : 6; nbSfx("jump", 500, 35); }
                else { flashlightOn = !flashlightOn; nbSfx("jump", flashlightOn ? 800 : 400, 20); }
            }
        } else { dnLk = false; repairProg = 0; }
        float rot = nbLeft() ? -0.22f : (nbRight() ? 0.22f : 0.0f);
        if (rot != 0.0f) { float a = atan2f(dirY, dirX) + rot; dirX = cosf(a); dirY = sinf(a); planeX = -0.66f * dirY; planeY = 0.66f * dirX; }
        bool up = nbUp();
        if (up && !upLk && jumpZ == 0.0f) { upLk = true; jumpVel = 0.14f; bhopCombo = (now - landTime < 380) ? min(5, bhopCombo + 1) : 1; nbSfx("jump", 600 + bhopCombo * 120, 25); } else if (!up) upLk = false;
        if (jumpZ > 0.0f || jumpVel != 0.0f) { jumpZ += jumpVel; jumpVel -= 0.018f; if (jumpZ <= 0.0f) { jumpZ = 0; jumpVel = 0; landTime = now; } } else if (now - landTime > 420) bhopCombo = 0;
        float spd = 0.095f + bhopCombo * 0.025f;
        if (nbOk()) {
            float nx = posX + dirX * spd, ny = posY + dirY * spd;
            uint8_t cx = worldMap[currentFloor][(int)nx][(int)posY], cy = worldMap[currentFloor][(int)posX][(int)ny];
            if (cx == 28 || cy == 28) {
                nbSfx("alert", 110, 300);
                if (currentFloor == 0) { currentFloor = 2; playerZ = 2.0f; posX = 3.5f; posY = 3.5f; }
                else { currentFloor = 0; playerZ = 0.0f; posX = 2.5f; posY = 2.5f; }
            } else {
                if (cx == 0 || cx == 4 || cx == 7 || cx == 10 || cx == 12) posX = nx;
                if (cy == 0 || cy == 4 || cy == 7 || cy == 10 || cy == 12) posY = ny;
            }
        }
        int pr = (int)posX, pc = (int)posY;
        if (currentFloor != 2 && pr >= 52 && pr <= 57 && pc >= 30 && pc <= 33) { playerZ = constrain((posX - 52.0f) / 5.0f, 0.0f, 1.0f); currentFloor = (playerZ >= 0.5f) ? 1 : 0; }
        else { playerZ = (float)currentFloor; }
                uint8_t curCell = worldMap[currentFloor][(int)posX][(int)posY];
        inSafeZone = (curCell == 4 || curCell == 7);
        
        static float allyAng[MAX_PLAYERS] = {0.0f, 3.14f, 1.57f}, allyJVel[MAX_PLAYERS] = {0};
        for (int p = 0; p < MAX_PLAYERS; p++) {
            if (!allies[p].alive) {
                if (now >= allies[p].respawnTime) { allies[p].alive = true; allies[p].floor = currentFloor; allies[p].x = (currentFloor == 0) ? 2.5f : 2.5f; allies[p].y = (currentFloor == 0) ? 2.5f : (MAP_SIZE - 3.5f); }
                continue;
            }
            int fl = allies[p].floor;
            if (fl != currentFloor && currentFloor != 2 && (surviveSec % 10 == 0) && (fastRand() % 25 == 0)) { allies[p].floor = fl = currentFloor; allies[p].x = posX; allies[p].y = posY; }

            float minBotD = 99.0f, botX = 0, botY = 0;
            for (int b = 0; b < MAX_BOTS; b++) if (bots[b].floor == fl) {
                float bd = hypotf(allies[p].x - bots[b].x, allies[p].y - bots[b].y);
                if (bd < minBotD) { minBotD = bd; botX = bots[b].x; botY = bots[b].y; }
            }

            // 1. Tim muc tieu: Sua dien -> Chay tron Nextbot -> Di theo nguoi choi
            float goalX = posX, goalY = posY; bool hasGoal = (hypotf(posX - allies[p].x, posY - allies[p].y) > 4.5f);
            if (blackout && minBotD > 5.0f) {
                int bx[3] = {12, 36, 20}, by[3] = {18, 12, 31}, bf[3] = {0, 0, 1};
                for (int k = 0; k < 3; k++) if (bf[k] == fl && worldMap[fl][bx[k]][by[k]] == 8) {
                    goalX = bx[k] + 0.5f; goalY = by[k] + 0.5f; hasGoal = true;
                    if (hypotf(allies[p].x - goalX, allies[p].y - goalY) < 1.6f) {
                        allies[p].fixTimer++; allies[p].jumpZ = 0;
                        if (allies[p].fixTimer >= 65) { worldMap[fl][bx[k]][by[k]] = 9; fixedBoxes++; allies[p].fixTimer = 0; nbSfx("jump", 950, 60); if (fixedBoxes >= 3) { blackout = false; nextBlackoutTime = now + 45000; } }
                        goto next_ally;
                    }
                    break;
                }
            } else if (minBotD <= 10.0f) {
                goalX = (fl == 0) ? 2.5f : 2.5f; goalY = (fl == 0) ? 2.5f : (MAP_SIZE - 3.5f); hasGoal = true;
            }
            allies[p].fixTimer = 0;

            // 2. Nhay B-Hop that khi chay tron hoac di xa
            if (allies[p].jumpZ <= 0.0f && (minBotD <= 10.0f || (hasGoal && (fastRand() % 35 == 0)))) allyJVel[p] = 0.13f;
            if (allies[p].jumpZ > 0.0f || allyJVel[p] != 0.0f) { allies[p].jumpZ += allyJVel[p]; allyJVel[p] -= 0.018f; if (allies[p].jumpZ <= 0.0f) { allies[p].jumpZ = 0.0f; allyJVel[p] = 0.0f; } }

            // 3. Lai goc xoay muot & cam bien ne tuong 5 tia (khong bao gio bat nay)
            {
                float bestA = allyAng[p], bestScore = -9999.0f;
                float cand[7] = {0.0f, 0.35f, -0.35f, 0.78f, -0.78f, 1.35f, -1.35f};
                for (int c = 0; c < 7; c++) {
                    float a = allyAng[p] + cand[c], dx = cosf(a), dy = sinf(a);
                    if (!allyCanWalk(fl, allies[p].x + dx * 0.45f, allies[p].y + dy * 0.45f)) continue;
                    float clearD = allyCanWalk(fl, allies[p].x + dx * 1.1f, allies[p].y + dy * 1.1f) ? 1.5f : 0.4f;
                    float sc = clearD - fabsf(cand[c]) * 0.6f + ((fastRand() % 10) * 0.02f);
                    if (hasGoal) sc -= hypotf(allies[p].x + dx - goalX, allies[p].y + dy - goalY) * 0.8f;
                    if (minBotD <= 10.0f) sc += hypotf(allies[p].x + dx - botX, allies[p].y + dy - botY) * 1.2f;
                    if (sc > bestScore) { bestScore = sc; bestA = a; }
                }
                if (bestScore < -9000.0f) allyAng[p] += 1.57f; // Re ngang 90 do neu bi bit duong
                else allyAng[p] = bestA;

                float spd = (minBotD <= 10.0f) ? 0.125f : 0.075f;
                float nx = allies[p].x + cosf(allyAng[p]) * spd, ny = allies[p].y + sinf(allyAng[p]) * spd;
                if (allyCanWalk(fl, nx, allies[p].y)) allies[p].x = nx; else allyAng[p] += 0.35f;
                if (allyCanWalk(fl, allies[p].x, ny)) allies[p].y = ny; else allyAng[p] -= 0.35f;
            }
            for (int b = 0; b < MAX_BOTS; b++) if (bots[b].floor == fl && worldMap[fl][(int)allies[p].x][(int)allies[p].y] != 4 && hypotf(allies[p].x - bots[b].x, allies[p].y - bots[b].y) < 0.5f) { allies[p].alive = false; allies[p].respawnTime = now + 8000; break; }
            next_ally:;
        }

        float nearD = 99.0f;
        for (int i = 0; i < MAX_BOTS; i++) {
            if (bots[i].floor != currentFloor && (surviveSec % 6 == 0)) bots[i].floor = currentFloor;
            if (bots[i].floor != currentFloor) continue;
            float targetX = posX, targetY = posY; bool targetSafe = inSafeZone;
            float dPlayer = sqrtf((posX - bots[i].x) * (posX - bots[i].x) + (posY - bots[i].y) * (posY - bots[i].y));
            if (dPlayer < nearD) nearD = dPlayer;
            float bestTargetDist = inSafeZone ? 9999.0f : dPlayer;
            for (int p = 0; p < MAX_PLAYERS; p++) if (allies[p].alive && allies[p].floor == currentFloor && worldMap[currentFloor][(int)allies[p].x][(int)allies[p].y] != 4) {
                float dAlly = sqrtf((allies[p].x - bots[i].x) * (allies[p].x - bots[i].x) + (allies[p].y - bots[i].y) * (allies[p].y - bots[i].y));
                if (dAlly < bestTargetDist) { bestTargetDist = dAlly; targetX = allies[p].x; targetY = allies[p].y; targetSafe = false; }
            }
        if (targetSafe && bestTargetDist < 900.0f && worldMap[currentFloor][(int)targetX][(int)targetY] != 4 && worldMap[currentFloor][(int)targetX][(int)targetY] != 7) targetSafe = false;
        if (targetSafe) { targetX = MAP_SIZE / 2.0f + ((i % 2) ? 14.0f : -14.0f); targetY = MAP_SIZE / 2.0f + ((i < 2) ? 14.0f : -14.0f); }
            float bSpd = bots[i].speed + min(0.045f, surviveSec * 0.0005f);
            if (dPlayer > 0.05f) {
                int bestDir = -1; float bestScore = targetSafe ? -9999.0f : 9999.0f;
                for (int k = 0; k < 8; k++) {
                    float nx = bots[i].x + dir8X[k] * bSpd, ny = bots[i].y + dir8Y[k] * bSpd; uint8_t bc = worldMap[currentFloor][(int)nx][(int)ny];
                    if (bc == 0 || bc == 12 || (currentFloor == 0 && bc == 2 && !targetSafe)) {
                        float nd = sqrtf((targetX - nx) * (targetX - nx) + (targetY - ny) * (targetY - ny));
                        if ((!targetSafe && nd < bestScore) || (targetSafe && nd > bestScore)) { bestScore = nd; bestDir = k; }
                    }
                }
                if (bestDir != -1) {
                    float nx = bots[i].x + dir8X[bestDir] * bSpd, ny = bots[i].y + dir8Y[bestDir] * bSpd; int cx = (int)nx, cy = (int)ny;
                    if (currentFloor == 0 && worldMap[0][cx][cy] == 2) {
                        int tx = cx + ((dir8X[bestDir] > 0.3f) ? 1 : ((dir8X[bestDir] < -0.3f) ? -1 : 0)), ty = cy + ((dir8Y[bestDir] > 0.3f) ? 1 : ((dir8Y[bestDir] < -0.3f) ? -1 : 0));
                        if (tx > 1 && tx < MAP_SIZE - 2 && ty > 1 && ty < MAP_SIZE - 2 && worldMap[0][tx][ty] == 0) { worldMap[0][tx][ty] = 2; worldMap[0][cx][cy] = 0; nbSfx("alert", 140, 60); } else continue;
                    }
                    bots[i].x = nx; bots[i].y = ny;
                }
            }
            if (dPlayer < 0.48f && !inSafeZone) {
                killerType = bots[i].type; nbSfx("jumpscare", 150, 450);
                if (jumpscareEnabled) { nbState = NB_JUMPSCARE; jumpscareStart = now; }
                else { nbState = NB_OVER; spr.fillSprite(NB_DARKRED); spr.setTextColor(NB_WHITE, NB_DARKRED); spr.setCursor(tftWidth / 2 - 42, tftHeight / 2 - 22); spr.print("BAN DA BI BAT!"); spr.setTextColor(NB_YELLOW, NB_DARKRED); spr.setCursor(tftWidth / 2 - 48, tftHeight / 2 - 6); spr.printf("SONG SOT: %d GIAY", surviveSec); spr.setTextColor(NB_CYAN, NB_DARKRED); spr.setCursor(tftWidth / 2 - 54, tftHeight / 2 + 14); spr.print("OK: Choi lai | DUOI: Menu"); tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer()); }
                break;
            }
        }
        if (nbState == NB_PLAY && nearD < 4.8f && !inSafeZone && (now - lastBeep > (unsigned long)(nearD * 150))) { lastBeep = now; nbSfx("alert", 320, 20); }
        if (nbState == NB_PLAY) render3D();
        delay(1);
    }
}

