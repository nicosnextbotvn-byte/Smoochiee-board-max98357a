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
#define NB_FLOOR 0x2124
#define NB_CEIL 0x10A2
#define MAP_SIZE 24
#define MAX_BOTS 4

// Bộ đệm lưu 4 ảnh Nextbot 32x32 (RGB565) nạp từ thẻ nhớ SD
static uint16_t botTex[MAX_BOTS][32 * 32];
static bool botTexLoaded[MAX_BOTS] = {false, false, false, false};

static void loadBotImagesFromSD() {
    for (int i = 0; i < MAX_BOTS; i++) {
        String path = "/nextbot_img/bot" + String(i) + ".bin";
        if (SD.exists(path)) {
            File f = SD.open(path, FILE_READ);
            if (f && f.size() >= 2048) { // 32 * 32 * 2 bytes = 2048 bytes
                f.read((uint8_t*)botTex[i], 2048);
                botTexLoaded[i] = true;
            }
            if (f) f.close();
        }
    }
}

// Bản đồ mô phỏng nn_mall (24x24): Sảnh trung tâm, 2 dãy gian hàng, hành lang chữ H & 4 Safe Zone
static const uint8_t worldMap[MAP_SIZE][MAP_SIZE] = {
    {1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1},
    {1,4,0,0,0,0,0,0,0,0,0,1,1,0,0,0,0,0,0,0,0,0,4,1},
    {1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1},
    {1,0,0,3,3,0,0,2,2,2,0,0,0,0,2,2,2,0,0,3,3,0,0,1},
    {1,0,0,3,3,0,0,2,0,0,0,0,0,0,0,0,2,0,0,3,3,0,0,1},
    {1,0,0,0,0,0,0,0,0,0,0,3,3,0,0,0,0,0,0,0,0,0,0,1},
    {1,0,0,0,0,0,0,0,0,0,0,3,3,0,0,0,0,0,0,0,0,0,0,1},
    {1,1,1,0,1,1,0,0,2,2,0,0,0,0,2,2,0,0,1,1,0,1,1,1},
    {1,0,0,0,0,1,0,0,2,2,0,0,0,0,2,2,0,0,1,0,0,0,0,1},
    {1,0,4,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,4,0,1},
    {1,0,0,0,0,1,0,0,0,0,1,4,4,1,0,0,0,0,1,0,0,0,0,1},
    {1,1,1,0,1,1,0,0,0,0,1,0,0,1,0,0,0,0,1,1,0,1,1,1},
    {1,0,0,0,0,0,0,3,0,0,0,0,0,0,0,0,3,0,0,0,0,0,0,1},
    {1,0,2,2,2,0,0,0,0,0,0,0,0,0,0,0,0,0,0,2,2,2,0,1},
    {1,0,2,0,0,0,0,3,0,0,2,2,2,2,0,0,3,0,0,0,0,2,0,1},
    {1,0,2,0,0,0,0,0,0,0,2,0,0,2,0,0,0,0,0,0,0,2,0,1},
    {1,0,0,0,0,1,1,0,1,1,2,0,0,2,1,1,0,1,1,0,0,0,0,1},
    {1,0,0,0,0,1,0,0,0,0,0,0,0,0,0,0,0,0,1,0,0,0,0,1},
    {1,0,3,3,0,0,0,0,0,0,0,3,3,0,0,0,0,0,0,0,3,3,0,1},
    {1,0,3,3,0,0,2,2,2,0,0,3,3,0,0,2,2,2,0,0,3,3,0,1},
    {1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1},
    {1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1},
    {1,4,0,0,0,0,0,0,0,0,0,1,1,0,0,0,0,0,0,0,0,0,4,1},
    {1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1}
};


struct Nextbot { float x, y; int type; float speed; bool active; };
enum NbState { NB_START, NB_PLAY, NB_PAUSE, NB_OVER };
static TFT_eSPI nbHost = TFT_eSPI();
static TFT_eSprite spr = TFT_eSprite(&nbHost);
static bool sprReady = false, inSafeZone = false;
static NbState nbState = NB_START;
static float posX = 3.5f, posY = 3.5f, dirX = 1.0f, dirY = 0.0f, planeX = 0.0f, planeY = 0.66f, jumpZ = 0.0f, jumpVel = 0.0f;
static int bhopCombo = 0, surviveSec = 0, escHoldProg = 0;
static unsigned long landTime = 0, startTime = 0, pauseStart = 0, totalPaused = 0;
static Nextbot bots[MAX_BOTS];
static float zBuffer[320];

static bool nbLeft()  { return check(PrevPress) || (digitalRead(39) == LOW); }
static bool nbRight() { return check(NextPress) || (digitalRead(38) == LOW); }
static bool nbUp()    { return check(UpPress)   || (digitalRead(41) == LOW); }
static bool nbDown()  { return check(DownPress) || (digitalRead(40) == LOW); }
static bool nbOk() {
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

static uint16_t shadeCol(uint16_t col, float d, bool dark) {
    float f = constrain((1.0f / (1.0f + d * d * 0.055f)) * (dark ? 0.74f : 1.0f), 0.1f, 1.0f);
    return ((uint8_t)(((col >> 11) & 0x1F) * f) << 11) | ((uint8_t)(((col >> 5) & 0x3F) * f) << 5) | (uint8_t)((col & 0x1F) * f);
}

static void drawBot(int t, int x0, int y0, int w, int h) {
    if (w < 3 || h < 3) return;
    // Nếu có ảnh thật trên thẻ nhớ SD -> Phóng to/thu nhỏ theo khoảng cách 3D
    if (botTexLoaded[t]) {
        int startX = max(0, x0), endX = min((int)tftWidth, x0 + w);
        int startY = max(0, y0), endY = min((int)tftHeight - 12, y0 + h);
        for (int py = startY; py < endY; py++) {
            int ty = ((py - y0) * 32) / h;
            for (int px = startX; px < endX; px++) {
                int tx = ((px - x0) * 32) / w;
                uint16_t col = botTex[t][ty * 32 + tx];
                if (col != 0x0000) spr.drawPixel(px, py, col); // Màu đen 0x0000 làm nền trong suốt
            }
        }
        return;
    }
    // Ảnh dự phòng mặc định nếu chưa chép file vào thẻ SD
    if (t == 0) {
        spr.fillRect(x0, y0, w, h, 0x18E3); spr.drawRect(x0, y0, w, h, NB_DARKRED);
        int ew = max(2, w / 4), eh = max(2, h / 4);
        spr.fillRect(x0 + w / 6, y0 + h / 5, ew, eh, NB_WHITE);
        spr.fillRect(x0 + w - w / 6 - ew, y0 + h / 5, ew, eh, NB_WHITE);
        spr.fillRect(x0 + w / 4, y0 + (h * 3) / 5, w / 2, max(2, h / 4), NB_BLACK);
    } else if (t == 1) {
        spr.fillRect(x0, y0, w, h, NB_DARKRED); spr.drawRect(x0, y0, w, h, NB_RED);
        int ew = max(2, w / 4), eh = max(2, h / 6);
        spr.fillRect(x0 + w / 5, y0 + h / 4, ew, eh, NB_YELLOW);
        spr.fillRect(x0 + w - w / 5 - ew, y0 + h / 4, ew, eh, NB_YELLOW);
        spr.fillRect(x0 + w / 5, y0 + (h * 3) / 5, (w * 3) / 5, max(2, h / 4), NB_WHITE);
    } else if (t == 2) {
        spr.fillRect(x0, y0 + h / 6, w, (h * 5) / 6, NB_BLUE);
        spr.fillRect(x0 + w / 5, y0 + h / 3, (w * 3) / 5, max(2, h / 5), NB_WHITE);
        spr.fillRect(x0 + w / 4, y0 + (h * 2) / 3, w / 2, max(2, h / 6), NB_ORANGE);
    } else {
        spr.fillRect(x0, y0, w, h, NB_WHITE); spr.drawRect(x0, y0, w, h, NB_BLACK);
        int ew = max(2, w / 5), eh = max(2, h / 4);
        spr.fillRect(x0 + w / 4, y0 + h / 5, ew, eh, NB_BLACK);
        spr.fillRect(x0 + w - w / 4 - ew, y0 + h / 5, ew, eh, NB_BLACK);
        spr.fillRect(x0 + w / 5, y0 + (h * 3) / 5, (w * 3) / 5, max(2, h / 4), NB_BLACK);
    }
}

static void resetNb() {
    nbState = NB_PLAY; posX = 2.5f; posY = 2.5f; dirX = 1.0f; dirY = 0.0f; planeX = 0.0f; planeY = 0.66f;
    jumpZ = 0; jumpVel = 0; bhopCombo = 0; startTime = millis(); totalPaused = 0; surviveSec = 0;
    bots[0] = {20.5f, 20.5f, 0, 0.044f, true};
    bots[1] = {20.5f, 3.5f,  1, 0.050f, true};
    bots[2] = {3.5f,  20.5f, 2, 0.058f, true};
    bots[3] = {12.5f, 15.5f, 3, 0.047f, true};
}



static void render3D() {
    int vH = tftHeight - 12, pOff = (int)(jumpZ * 26.0f), hor = constrain(vH / 2 + pOff, 0, vH);
    spr.fillRect(0, 0, tftWidth, hor, NB_CEIL);
    if (hor > 8) spr.fillRect(tftWidth / 2 - 28, hor / 3, 56, 2, 0x39E7);
    spr.fillRect(0, hor, tftWidth, vH - hor, NB_FLOOR);
    if (vH - hor > 18) { spr.fillRect(0, hor + (vH - hor) / 3, tftWidth, 2, 0x2965); spr.fillRect(0, hor + ((vH - hor) * 2) / 3, tftWidth, 3, 0x31A6); }

    for (int x = 0; x < tftWidth; x++) {
        float camX = 2.0f * x / (float)tftWidth - 1.0f, rDX = dirX + planeX * camX, rDY = dirY + planeY * camX;
        int mX = (int)posX, mY = (int)posY, stX = (rDX < 0) ? -1 : 1, stY = (rDY < 0) ? -1 : 1, hit = 0, side = 0;
        float dDX = (rDX == 0) ? 1e30f : fabs(1.0f / rDX), dDY = (rDY == 0) ? 1e30f : fabs(1.0f / rDY);
        float sDX = (rDX < 0) ? (posX - mX) * dDX : (mX + 1.0f - posX) * dDX;
        float sDY = (rDY < 0) ? (posY - mY) * dDY : (mY + 1.0f - posY) * dDY;
        while (!hit) {
            if (sDX < sDY) { sDX += dDX; mX += stX; side = 0; } else { sDY += dDY; mY += stY; side = 1; }
            if (mX < 0 || mX >= MAP_SIZE || mY < 0 || mY >= MAP_SIZE) { hit = 1; break; }
            hit = worldMap[mX][mY];
        }
        float dist = max(0.1f, (side == 0) ? (sDX - dDX) : (sDY - dDY)); zBuffer[x] = dist;
        float wX = (side == 0) ? (posY + dist * rDY) : (posX + dist * rDX); wX -= floorf(wX);
        int tx = (int)(wX * 16.0f), lH = (int)(vH / dist);
        int dS = max(0, -lH / 2 + vH / 2 + pOff), dE = min(vH - 1, lH / 2 + vH / 2 + pOff), len = dE - dS;
        if (len > 0) {
            uint16_t bc = (hit == 2) ? ((tx % 4 == 0) ? NB_BROWN : NB_WOOD) : (hit == 3) ? ((tx % 3 == 0) ? 0x52AA : NB_GRAY) : (hit == 4) ? ((tx >= 6 && tx <= 9) ? NB_WHITE : NB_GREEN) : ((tx == 0 || tx == 8) ? 0x018B : NB_BLUE);
            spr.drawFastVLine(x, dS, len, shadeCol(bc, dist, side == 1));
            if (len > 10 && dist < 9.0f) { uint16_t lc = shadeCol((hit == 4) ? NB_WHITE : NB_BLACK, dist, true); spr.drawPixel(x, dS + len / 3, lc); spr.drawPixel(x, dS + (len * 2) / 3, lc); }
        }
    }

    int ord[MAX_BOTS] = {0, 1, 2, 3}; float dSq[MAX_BOTS], minD = 99.0f;
    for (int i = 0; i < MAX_BOTS; i++) dSq[i] = (posX - bots[i].x) * (posX - bots[i].x) + (posY - bots[i].y) * (posY - bots[i].y);
    for (int i = 0; i < MAX_BOTS - 1; i++) for (int j = i + 1; j < MAX_BOTS; j++) if (dSq[ord[i]] < dSq[ord[j]]) { int t = ord[i]; ord[i] = ord[j]; ord[j] = t; }
    for (int i = 0; i < MAX_BOTS; i++) {
        int id = ord[i]; float d = sqrtf(dSq[id]); if (d < minD) minD = d;
        float sx = bots[id].x - posX, sy = bots[id].y - posY, inv = 1.0f / (planeX * dirY - dirX * planeY);
        float tx = inv * (dirY * sx - dirX * sy), ty = inv * (-planeY * sx + planeX * sy);
        if (ty > 0.15f) {
            int scX = (int)((tftWidth / 2) * (1 + tx / ty)), sH = abs((int)(vH / ty)), dY = -sH / 2 + vH / 2 + pOff;
            if (ty < zBuffer[constrain(scX, 0, tftWidth - 1)] && min(vH - dY, sH) > 0) drawBot(bots[id].type, scX - sH / 2, max(0, dY), sH, min(vH - dY, sH));
        }
    }
    if (minD < 3.8f && !inSafeZone && (millis() / 120) % 2 == 0) spr.drawRect(0, 0, tftWidth, vH, NB_RED);
    int mmX = tftWidth - 51, mmY = 3; spr.fillRect(mmX - 1, mmY - 1, 50, 50, NB_BLACK); spr.drawRect(mmX - 1, mmY - 1, 50, 50, NB_GRAY);
    for (int r = 0; r < MAP_SIZE; r++) for (int c = 0; c < MAP_SIZE; c++) if (worldMap[r][c]) spr.fillRect(mmX + c * 2, mmY + r * 2, 2, 2, (worldMap[r][c] == 4) ? NB_GREEN : (worldMap[r][c] == 2) ? NB_BROWN : NB_DARKGRAY);
    spr.fillRect(mmX + (int)posY * 2, mmY + (int)posX * 2, 2, 2, NB_YELLOW);
    for (int i = 0; i < MAX_BOTS; i++) spr.fillRect(mmX + (int)bots[i].y * 2, mmY + (int)bots[i].x * 2, 2, 2, NB_RED);

    spr.fillRect(0, vH, tftWidth, 12, NB_BLACK); spr.setTextSize(1); spr.setTextColor(NB_WHITE, NB_BLACK); spr.setCursor(3, vH + 2); spr.printf("TIME:%ds", surviveSec);
    spr.setCursor(62, vH + 2);
    if (inSafeZone) { spr.setTextColor(NB_GREEN, NB_BLACK); spr.print("[SAFE ZONE]"); }
    else if (bhopCombo > 0) { spr.setTextColor(NB_YELLOW, NB_BLACK); spr.printf("BHOP x%d!", bhopCombo); }
    else { spr.setTextColor(minD < 4.5f ? NB_RED : NB_GRAY, NB_BLACK); spr.printf("BOT:%.1fm", minD); }
    if (escHoldProg > 0) { int bw = tftWidth - 40; spr.fillRect(18, 20, bw + 4, 16, NB_BLACK); spr.drawRect(18, 20, bw + 4, 16, NB_RED); spr.fillRect(20, 22, (bw * escHoldProg) / 100, 12, NB_RED); }
    tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer());
}

void nextbot_setup() {
    if (!sprReady) { spr.setColorDepth(16); spr.createSprite(tftWidth, tftHeight); sprReady = true; }
    loadBotImagesFromSD();
        if (!sprReady) { spr.setColorDepth(16); spr.createSprite(tftWidth, tftHeight); sprReady = true; }
    nbState = NB_START; spr.fillSprite(NB_BLACK); spr.fillRect(8, 6, tftWidth - 16, 20, NB_RED);
    spr.setTextSize(1); spr.setTextColor(NB_WHITE, NB_RED); spr.setCursor(tftWidth / 2 - 48, 12); spr.print("NICO'S NEXTBOTS 3D");
    spr.setTextColor(NB_WHITE, NB_BLACK);
    spr.setCursor(8, 36); spr.print("- Giu OK: Di thang"); spr.setCursor(8, 48); spr.print("- Trai / Phai: Quay ngang nhanh");
    spr.setCursor(8, 60); spr.print("- Nut Tren: Nhay (B-Hop)"); spr.setCursor(8, 72); spr.print("- Nut Duoi: Pause game");
    spr.setTextColor(NB_GREEN, NB_BLACK); spr.setCursor(8, tftHeight - 14); spr.print("Bam OK de bat dau!");
    tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer()); nextbot_loop();
}

void nextbot_loop() {
    static unsigned long escStart = 0, lastEsc = 0, lastBeep = 0; static bool escHold = false, upLk = false, dnLk = false;
    while (true) {
        unsigned long now = millis();
        if (nbEsc()) { if (!escHold) { escHold = true; escStart = now; } lastEsc = now; }
        if (escHold) {
            if (!nbEsc() && (now - lastEsc > 250)) { escHold = false; escHoldProg = 0; }
            else if ((escHoldProg = min(100, (int)((now - escStart) * 100 / 3000))) >= 100) { escHold = false; escHoldProg = 0; stopAudioPlayback(); returnToMenu = true; break; }
        }
        if (nbState == NB_START || nbState == NB_OVER) { if (check(SelPress)) { nbSfx("jump", 900, 40); resetNb(); } delay(15); continue; }
        bool dn = nbDown();
        if (dn && !dnLk) {
            dnLk = true;
            if (nbState == NB_PLAY) { nbState = NB_PAUSE; pauseStart = now; spr.fillRect(24, tftHeight / 2 - 18, tftWidth - 48, 36, NB_BLACK); spr.drawRect(24, tftHeight / 2 - 18, tftWidth - 48, 36, NB_YELLOW); spr.setTextColor(NB_YELLOW, NB_BLACK); spr.setCursor(tftWidth / 2 - 30, tftHeight / 2 - 6); spr.print("TAM DUNG"); tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer()); }
            else if (nbState == NB_PAUSE) { totalPaused += (now - pauseStart); nbState = NB_PLAY; }
        } else if (!dn) dnLk = false;
        if (nbState == NB_PAUSE) { if (check(SelPress)) { totalPaused += (now - pauseStart); nbState = NB_PLAY; } delay(15); continue; }

        surviveSec = (now - startTime - totalPaused) / 1000;
            float rot = nbLeft() ? -0.22f : (nbRight() ? 0.22f : 0.0f);
        if (rot != 0.0f) { float odx = dirX, opx = planeX; dirX = dirX * cosf(rot) - dirY * sinf(rot); dirY = odx * sinf(rot) + dirY * cosf(rot); planeX = planeX * cosf(rot) - planeY * sinf(rot); planeY = opx * sinf(rot) + planeY * cosf(rot); }
        bool up = nbUp();
        if (up && !upLk && jumpZ == 0.0f) { upLk = true; jumpVel = 0.14f; bhopCombo = (now - landTime < 380) ? min(5, bhopCombo + 1) : 1; nbSfx("jump", 600 + bhopCombo * 120, 25); }
        else if (!up) upLk = false;
        if (jumpZ > 0.0f || jumpVel != 0.0f) { jumpZ += jumpVel; jumpVel -= 0.018f; if (jumpZ <= 0.0f) { jumpZ = 0; jumpVel = 0; landTime = now; } }
        else if (now - landTime > 420) bhopCombo = 0;

        float spd = 0.09f + bhopCombo * 0.024f;
        if (nbOk()) {
            float nx = posX + dirX * spd, ny = posY + dirY * spd;
            if (worldMap[(int)nx][(int)posY] == 0 || worldMap[(int)nx][(int)posY] == 4) posX = nx;
            if (worldMap[(int)posX][(int)ny] == 0 || worldMap[(int)posX][(int)ny] == 4) posY = ny;
        }
        inSafeZone = (worldMap[(int)posX][(int)posY] == 4);
        float nearD = 99.0f;
        for (int i = 0; i < MAX_BOTS; i++) {
            float dx = posX - bots[i].x, dy = posY - bots[i].y, d = sqrtf(dx * dx + dy * dy); if (d < nearD) nearD = d;
            float bSpd = bots[i].speed + min(0.028f, surviveSec * 0.0003f); if (inSafeZone) { dx = -dx; dy = -dy; }
            if (d > 0.05f) {
                float vx = (dx / d) * bSpd, vy = (dy / d) * bSpd;
                bool mx = (worldMap[(int)(bots[i].x + vx)][(int)bots[i].y] == 0), my = (worldMap[(int)bots[i].x][(int)(bots[i].y + vy)] == 0);
                if (mx) bots[i].x += vx; if (my) bots[i].y += vy;
                if (!mx && my) bots[i].y += (vy >= 0 ? bSpd * 0.5f : -bSpd * 0.5f);
                if (!my && mx) bots[i].x += (vx >= 0 ? bSpd * 0.5f : -bSpd * 0.5f);
            }
            if (d < 0.48f && !inSafeZone) {
                nbState = NB_OVER; nbSfx("jumpscare", 180, 350); spr.fillSprite(NB_DARKRED); drawBot(bots[i].type, tftWidth / 2 - 36, 8, 72, 72);
                spr.setTextColor(NB_WHITE, NB_DARKRED); spr.setCursor(tftWidth / 2 - 42, tftHeight - 28); spr.print("BAN DA BI BAT!");
                spr.setTextColor(NB_YELLOW, NB_DARKRED); spr.setCursor(tftWidth / 2 - 48, tftHeight - 16); spr.printf("SONG SOT: %d GIAY", surviveSec);
                tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer()); break;
            }
        }
        if (nbState == NB_PLAY && nearD < 4.8f && !inSafeZone && (now - lastBeep > (unsigned long)(nearD * 150))) { lastBeep = now; nbSfx("alert", 320, 20); }
        if (nbState == NB_PLAY) render3D();
        delay(16);
    }
}
