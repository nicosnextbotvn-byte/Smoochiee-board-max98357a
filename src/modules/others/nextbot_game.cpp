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

// 0:Trong, 1:Tuong, 2:Xe/Ke, 3:Cot, 4:SafeZone, 6:CuaDong, 7:CuaMo, 8:HopDienHong, 9:HopDienSua, 10:DocTang, 12:CuaTuDong, 13:ShopTienLoi, 14:ShopThoiTrang, 15:KhuAmThuc, 16:PosterCu, 17:GheBang, 18:MayBanNuoc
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
    uint32_t x = rngState;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return rngState = x;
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
    for (int f = 0; f < 2; f++) {
        for (int i = 0; i < MAP_SIZE; i++) {
            worldMap[f][0][i] = worldMap[f][MAP_SIZE - 1][i] = (i % 7 == 3) ? 16 : 1;
            worldMap[f][i][0] = worldMap[f][i][MAP_SIZE - 1] = (i % 7 == 4) ? 16 : 1;
        }
    }
    // TANG 1: Cot be tong, dan xe o to day dac, coc tieu & thung hang kho
    for (int r = 6; r < MAP_SIZE - 6; r += 6) for (int c = 6; c < MAP_SIZE - 6; c += 6) worldMap[0][r][c] = 3;
    for (int r = 6; r < MAP_SIZE - 8; r += 6) {
        for (int c = 8; c < MAP_SIZE - 9; c += 6) {
            if ((r + c) % 12 == 0) { worldMap[0][r][c] = 19; continue; }
            worldMap[0][r][c] = 2; worldMap[0][r][c + 1] = 2;
        }
    }
    for (int r = 10; r < 50; r += 10) {
        worldMap[0][r][2] = 18; worldMap[0][r + 2][2] = 17;
        worldMap[0][r][MAP_SIZE - 3] = 20; worldMap[0][r + 1][MAP_SIZE - 3] = 21;
    }
    for (int c = 10; c < 52; c += 8) { worldMap[0][28][c] = 19; worldMap[0][34][c] = 19; }

    // TANG 2: Tuong ngan shop & cua truot tu dong
    for (int r = 10; r < MAP_SIZE - 10; r++) {
        worldMap[1][r][20] = (r % 6 == 2) ? 16 : 1;
        worldMap[1][r][43] = (r % 6 == 4) ? 16 : 1;
    }
    for (int c = 1; c < MAP_SIZE - 1; c++) { if (c < 20 || c > 43) { worldMap[1][24][c] = 1; worldMap[1][42][c] = 1; } }
    worldMap[1][16][20] = worldMap[1][17][20] = 12; worldMap[1][32][20] = worldMap[1][33][20] = 12; worldMap[1][50][20] = worldMap[1][51][20] = 12;
    worldMap[1][16][43] = worldMap[1][17][43] = 12; worldMap[1][32][43] = worldMap[1][33][43] = 12; worldMap[1][50][43] = worldMap[1][51][43] = 12;

    for (int r = 12; r < 22; r += 4) { worldMap[1][r][8] = worldMap[1][r][9] = 13; worldMap[1][r][54] = worldMap[1][r][55] = 13; }
    for (int r = 26; r < 38; r += 4) { worldMap[1][r][8] = worldMap[1][r][9] = 14; worldMap[1][r][54] = worldMap[1][r][55] = 14; }
    for (int r = 44; r < 54; r += 4) { worldMap[1][r][8] = worldMap[1][r][9] = 15; worldMap[1][r][54] = worldMap[1][r][55] = 15; worldMap[1][r][14] = 25; worldMap[1][r][49] = 25; }

    for (int r = 12; r < MAP_SIZE - 12; r += 6) {
        worldMap[1][r][25] = worldMap[1][r][38] = 3;
        worldMap[1][r][27] = 22; worldMap[1][r][36] = 22;
        worldMap[1][r + 2][31] = 17; worldMap[1][r + 2][32] = 17;
        worldMap[1][r + 2][29] = 23;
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

    // TANG BI MAT (currentFloor == 2): THE BACKROOMS LEVEL 0
    for (int r = 0; r < MAP_SIZE; r++) {
        for (int c = 0; c < MAP_SIZE; c++) {
            if (r == 0 || r == MAP_SIZE - 1 || c == 0 || c == MAP_SIZE - 1) worldMap[2][r][c] = 26;
            else if ((r % 6 == 0 && c % 4 != 0) || (c % 6 == 0 && r % 4 != 0)) worldMap[2][r][c] = 26;
            else if (r % 8 == 3 && c % 8 == 3) worldMap[2][r][c] = 27;
        }
    }
    for (int r = 2; r < 6; r++) for (int c = 2; c < 6; c++) worldMap[2][r][c] = 0;
    worldMap[2][MAP_SIZE - 4][MAP_SIZE - 4] = 28;
    worldMap[0][3][MAP_SIZE - 4] = 28;
}

static uint16_t shadeCol(uint16_t col, float d, bool dark, float normX, float normY) {
    float f = 0.0f;
    if (!blackout) {
        f = 1.0f / (1.0f + d * d * 0.032f);
        if (flashlightOn && (normX * normX + normY * normY < 0.25f)) f *= 1.25f;
    } else {
        float rSq = normX * normX + normY * normY;
        if (flashlightOn && rSq < 0.34f) {
            float circleFalloff = 1.0f - (rSq / 0.34f);
            f = (1.35f / (1.0f + d * d * 0.055f)) * circleFalloff;
        } else { f = 0.08f; }
    }
    if (dark) f *= 0.78f;
    f = constrain(f, blackout ? 0.06f : 0.16f, 1.0f);
    uint8_t r = max(1, (int)(((col >> 11) & 0x1F) * f));
    uint8_t g = max(2, (int)(((col >> 5) & 0x3F) * f));
    uint8_t b = max(1, (int)((col & 0x1F) * f));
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
        int nx = r % (tftWidth - 4);
        int ny = (r >> 9) % vH;
        int len = 1 + ((r >> 18) & 0x03);
        uint8_t tone = (r >> 21) & 0x03;
}
// AI NEXTBOT: Duoi theo muc tieu gan nhat (nguoi choi hoac Bot Player)
float nearD = 99.0f;
for (int i = 0; i < MAX_BOTS; i++) {
if (bots[i].floor != currentFloor && (surviveSec % 6 == 0)) bots[i].floor = currentFloor;
if (bots[i].floor != currentFloor) continue;
float targetX = posX, targetY = posY;
bool targetSafe = inSafeZone;
float dPlayer = sqrtf((posX - bots[i].x) * (posX - bots[i].x) + (posY - bots[i].y) * (posY - bots[i].y));
if (dPlayer < nearD) nearD = dPlayer;
float bestTargetDist = inSafeZone ? 9999.0f : dPlayer;
for (int p = 0; p < MAX_PLAYERS; p++) {
if (allies[p].alive && allies[p].floor == currentFloor && worldMap[currentFloor][(int)allies[p].x][(int)allies[p].y] != 4) {
float dAlly = sqrtf((allies[p].x - bots[i].x) * (allies[p].x - bots[i].x) + (allies[p].y - bots[i].y) * (allies[p].y - bots[i].y));
if (dAlly < bestTargetDist) {
bestTargetDist = dAlly;
targetX = allies[p].x; targetY = allies[p].y;
targetSafe = false;
}
}
}
float bSpd = bots[i].speed + min(0.045f, surviveSec * 0.0005f);
if (dPlayer > 0.05f) {
int bestDir = -1; float bestScore = targetSafe ? -9999.0f : 9999.0f;
for (int k = 0; k < 8; k++) {
float nx = bots[i].x + dir8X[k] * bSpd, ny = bots[i].y + dir8Y[k] * bSpd;
int cellX = (int)nx, cellY = (int)ny;
uint8_t bc = worldMap[currentFloor][cellX][cellY];
bool canPushCar = (currentFloor == 0 && bc == 2 && !targetSafe);
if (bc == 0 || bc == 12 || canPushCar) {
float nd = sqrtf((targetX - nx) * (targetX - nx) + (targetY - ny) * (targetY - ny));
if ((!targetSafe && nd < bestScore) || (targetSafe && nd > bestScore)) { bestScore = nd; bestDir = k; }
}
}
if (bestDir != -1) {
float nx = bots[i].x + dir8X[bestDir] * bSpd, ny = bots[i].y + dir8Y[bestDir] * bSpd;
int cx = (int)nx, cy = (int)ny;
if (currentFloor == 0 && worldMap[0][cx][cy] == 2) {
int sx = (dir8X[bestDir] > 0.3f) ? 1 : ((dir8X[bestDir] < -0.3f) ? -1 : 0);
int sy = (dir8Y[bestDir] > 0.3f) ? 1 : ((dir8Y[bestDir] < -0.3f) ? -1 : 0);
int tx = cx + sx, ty = cy + sy;
if (tx > 1 && tx < MAP_SIZE - 2 && ty > 1 && ty < MAP_SIZE - 2 && worldMap[0][tx][ty] == 0) {
worldMap[0][tx][ty] = 2;
worldMap[0][cx][cy] = 0;
nbSfx("alert", 140, 60);
} else {
continue;
}
}
bots[i].x = nx; bots[i].y = ny;
}
}
if (dPlayer < 0.48f && !inSafeZone) {
killerType = bots[i].type;
nbSfx("jumpscare", 150, 450);
if (jumpscareEnabled) {
nbState = NB_JUMPSCARE;
jumpscareStart = now;
} else {
nbState = NB_OVER;
spr.fillSprite(NB_DARKRED);
spr.setTextColor(NB_WHITE, NB_DARKRED); spr.setCursor(tftWidth / 2 - 42, tftHeight / 2 - 22); spr.print("BAN DA BI BAT!");
spr.setTextColor(NB_YELLOW, NB_DARKRED); spr.setCursor(tftWidth / 2 - 48, tftHeight / 2 - 6); spr.printf("SONG SOT: %d GIAY", surviveSec);
spr.setTextColor(NB_CYAN, NB_DARKRED); spr.setCursor(tftWidth / 2 - 54, tftHeight / 2 + 14); spr.print("OK: Choi lai | DUOI: Menu");
tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer());
}
break;
}
}
if (nbState == NB_PLAY && nearD < 4.8f && !inSafeZone && (now - lastBeep > (unsigned long)(nearD * 150))) { lastBeep = now; nbSfx("alert", 320, 20); }
if (nbState == NB_PLAY) render3D();
delay(1);
}
}
