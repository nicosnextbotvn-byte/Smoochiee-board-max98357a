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
#define MAP_SIZE 48
#define MAX_BOTS 4

// 0:Trong, 1:Tuong, 2:Xe hoi/Ke go, 3:Cot, 4:San SafeZone, 6:Cua Dong, 7:Cua Mo, 8:Hop Dien Hong, 9:Hop Dien Sua, 10:Doc Tang, 12:Cua Tu Dong Mall
static uint8_t worldMap[2][MAP_SIZE][MAP_SIZE];
static uint16_t botTex[MAX_BOTS][32 * 32];
static bool botTexLoaded[MAX_BOTS] = {false, false, false, false};

struct Nextbot { float x, y; int type; float speed; int floor; };
enum NbState { NB_START, NB_PLAY, NB_OVER };
static TFT_eSPI nbHost = TFT_eSPI();
static TFT_eSprite spr = TFT_eSprite(&nbHost);
static bool sprReady = false, inSafeZone = false, flashlightOn = true, blackout = false;
static NbState nbState = NB_START;
static int currentFloor = 0, fixedBoxes = 0;
static float posX = 6.5f, posY = 6.5f, dirX = 1.0f, dirY = 0.0f, planeX = 0.0f, planeY = 0.66f, jumpZ = 0.0f, jumpVel = 0.0f, playerZ = 0.0f;
static int bhopCombo = 0, surviveSec = 0, escHoldProg = 0, repairProg = 0, lookObj = 0, lookMX = -1, lookMY = -1;
static unsigned long landTime = 0, startTime = 0, nextBlackoutTime = 0;
static Nextbot bots[MAX_BOTS];
static float zBuffer[320];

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
            worldMap[f][0][i] = worldMap[f][MAP_SIZE - 1][i] = 1;
            worldMap[f][i][0] = worldMap[f][i][MAP_SIZE - 1] = 1;
        }
    }
    // TANG 1: Bai do xe khong lo 48x48
    for (int r = 6; r < MAP_SIZE - 6; r += 6) for (int c = 6; c < MAP_SIZE - 6; c += 6) worldMap[0][r][c] = 3;
    for (int r = 6; r < MAP_SIZE - 8; r += 6) for (int c = 8; c < MAP_SIZE - 9; c += 6) { worldMap[0][r][c] = 2; worldMap[0][r][c + 1] = 2; }

    // TANG 2: Trung tam thuong mai nn_mall voi cac Cua Hang & Cua Tu Dong (12)
    // Chia khu vuc cac gian hang xung quanh hanh lang trung tam
    for (int r = 10; r < MAP_SIZE - 10; r++) {
        worldMap[1][r][16] = 1; worldMap[1][r][31] = 1; // Vach ngan day cua hang trai & phai
    }
    for (int c = 1; c < MAP_SIZE - 1; c++) {
        if (c < 16 || c > 31) { worldMap[1][20][c] = 1; worldMap[1][30][c] = 1; } // Chia 3 gian hang moi ben
    }
    // Dat Cua Truot Tu Dong (ma 12) noi thong cac gian hang nn_mall voi hanh lang
    worldMap[1][14][16] = worldMap[1][15][16] = 12;
    worldMap[1][24][16] = worldMap[1][25][16] = 12;
    worldMap[1][34][16] = worldMap[1][35][16] = 12;
    worldMap[1][14][31] = worldMap[1][15][31] = 12;
    worldMap[1][24][31] = worldMap[1][25][31] = 12;
    worldMap[1][34][31] = worldMap[1][35][31] = 12;

    // Trang tri ke go (2) va cot sanh (3) ben trong cac gian hang Tang 2
    for (int r = 12; r < MAP_SIZE - 12; r += 5) {
        worldMap[1][r][6] = worldMap[1][r][7] = 2;
        worldMap[1][r][40] = worldMap[1][r][41] = 2;
        worldMap[1][r][21] = worldMap[1][r][26] = 3;
    }

    // CON DOC XE CHAY (RAMP) NOI TANG 1 LEN TANG 2 (Hang 38 -> 43, Cot 22..25)
    for (int r = 38; r <= 43; r++) {
        for (int c = 22; c <= 25; c++) { worldMap[0][r][c] = 10; worldMap[1][r][c] = 10; }
        worldMap[0][r][21] = worldMap[0][r][26] = 3;
        worldMap[1][r][21] = worldMap[1][r][26] = 3;
    }

    // Phong Safe Zone Tang 1 & Tang 2
    for (int r = 1; r < 5; r++) for (int c = 1; c < 5; c++) worldMap[0][r][c] = (r == 4 || c == 4) ? 1 : 4;
    worldMap[0][4][2] = 6;
    for (int r = 1; r < 5; r++) for (int c = MAP_SIZE - 5; c < MAP_SIZE - 1; c++) worldMap[1][r][c] = (r == 4 || c == MAP_SIZE - 5) ? 1 : 4;
    worldMap[1][4][MAP_SIZE - 3] = 6;

    // 3 Hop cau dao sua dien
    worldMap[0][12][18] = 8;
    worldMap[0][30][12] = 8;
    worldMap[1][18][23] = 8;
}

// Nhận thêm tọa độ khoảng cách tới tâm màn hình (distFromCenter: 0.0 ở tâm -> 1.0 ở rìa)
static uint16_t shadeCol(uint16_t col, float d, bool dark, float normX, float normY) {
    float f = 0.0f;
    if (!blackout) {
        // TRỜI SÁNG: Hiển thị bình thường toàn màn hình như bản cũ!
        f = 1.0f / (1.0f + d * d * 0.035f);
        if (flashlightOn && (normX * normX + normY * normY < 0.25f)) f *= 1.25f; // Bật đèn lúc sáng thì tâm sáng hơn chút
    } else {
        // MẤT ĐIỆN: Tối sầm toàn bộ, chỉ sáng bên trong VÒNG TRÒN đèn pin quanh tâm (+)
        float rSq = normX * normX + normY * normY; // Bán kính bình phương tính từ tâm màn hình
        if (flashlightOn && rSq < 0.32f) {
            float circleFalloff = 1.0f - (rSq / 0.32f); // Sáng mạnh ở tâm vòng tròn, mờ dần ra viền tròn
            f = (1.35f / (1.0f + d * d * 0.06f)) * circleFalloff;
        } else {
            f = 0.04f; // Ngoài vòng tròn (hoặc khi tắt đèn): Tối như lúc chưa bật đèn!
        }
    }
    if (dark) f *= 0.78f;
    f = constrain(f, blackout ? 0.03f : 0.14f, 1.0f);
    return ((uint8_t)(((col >> 11) & 0x1F) * f) << 11) | ((uint8_t)(((col >> 5) & 0x3F) * f) << 5) | (uint8_t)((col & 0x1F) * f);
}

static void drawBot(int t, int x0, int y0, int w, int h, float dist) {
    if (w < 3 || h < 3) return;
    int sX = max(0, x0), eX = min((int)tftWidth, x0 + w), sY = max(0, y0), eY = min((int)tftHeight - 12, y0 + h);
    if (botTexLoaded[t]) {
        for (int px = sX; px < eX; px++) {
            if (dist >= zBuffer[px]) continue;
            int tx = ((px - x0) * 32) / w;
            for (int py = sY; py < eY; py++) {
                int ty = ((py - y0) * 32) / h;
                uint16_t col = botTex[t][ty * 32 + tx]; col = (col >> 8) | (col << 8);
                if (col != 0x0000) spr.drawPixel(px, py, col);
            }
        }
        return;
    }
    int midX = constrain(x0 + w / 2, 0, tftWidth - 1);
    if (dist >= zBuffer[midX] || eY <= sY) return;
    uint16_t bg = (t == 0) ? 0x18E3 : (t == 1) ? NB_DARKRED : (t == 2) ? NB_BLUE : NB_WHITE;
    spr.fillRect(sX, sY, eX - sX, eY - sY, bg);
    int ew = max(2, w / 4), eh = max(2, h / 5);
    uint16_t ec = (t == 1) ? NB_YELLOW : (t == 3) ? NB_BLACK : NB_WHITE;
    spr.fillRect(x0 + w / 5, y0 + h / 4, ew, eh, ec); spr.fillRect(x0 + w - w / 5 - ew, y0 + h / 4, ew, eh, ec);
}
static void resetNb() {
    fixedBoxes = 0; blackout = false; flashlightOn = true; repairProg = 0; playerZ = 0.0f;
    buildDualFloorMap();
    nbState = NB_PLAY; posX = 8.5f; posY = 8.5f; dirX = 1.0f; dirY = 0.0f; planeX = 0.0f; planeY = 0.66f;
    jumpZ = 0; jumpVel = 0; bhopCombo = 0; startTime = millis(); nextBlackoutTime = startTime + 40000; surviveSec = 0;
    bots[0] = {42.5f, 42.5f, 0, 0.085f, 0};
    bots[1] = {42.5f, 6.5f,  1, 0.092f, 0};
    bots[2] = {6.5f,  42.5f, 2, 0.108f, 1};
    bots[3] = {24.5f, 24.5f, 3, 0.088f, 1};
}

static void render3D() {
    int vH = tftHeight - 12;
    int pOff = (int)((jumpZ + (playerZ - currentFloor) * 0.6f) * 28.0f);
    int hor = constrain(vH / 2 + pOff, 0, vH);

    // 1. Vẽ Trần & Sàn bình thường khi trời sáng; tối sầm khi mất điện
    spr.fillRect(0, 0, tftWidth, hor, blackout ? 0x0000 : (currentFloor == 0 ? 0x18E3 : 0x1082));
    spr.fillRect(0, hor, tftWidth, vH - hor, blackout ? 0x0841 : (currentFloor == 0 ? 0x2945 : 0x3186));

    // Nếu mất điện & đang bật đèn pin -> Vẽ quầng sáng VÒNG TRÒN trên mặt sàn/trần quanh tâm (+)
    if (blackout && flashlightOn) {
        spr.fillCircle(tftWidth / 2, vH / 2, vH / 2 - 4, 0x18E3);
        spr.fillCircle(tftWidth / 2, vH / 2, vH / 3, 0x2945);
    }

    lookObj = 0; lookMX = -1; lookMY = -1;
    for (int x = 0; x < tftWidth; x += 2) {
        float camX = 2.0f * x / (float)tftWidth - 1.0f, rDX = dirX + planeX * camX, rDY = dirY + planeY * camX;
        int mX = (int)posX, mY = (int)posY, stX = (rDX < 0) ? -1 : 1, stY = (rDY < 0) ? -1 : 1, hit = 0, side = 0;
        float dDX = (rDX == 0) ? 1e30f : fabsf(1.0f / rDX), dDY = (rDY == 0) ? 1e30f : fabsf(1.0f / rDY);
        float sDX = (rDX < 0) ? (posX - mX) * dDX : (mX + 1.0f - posX) * dDX;
        float sDY = (rDY < 0) ? (posY - mY) * dDY : (mY + 1.0f - posY) * dDY;

        int steps = 0, rampHit = 0; float rampDist = 0, rampFrac = 0;
        while (!hit && steps < 20) {
            if (sDX < sDY) { sDX += dDX; mX += stX; side = 0; } else { sDY += dDY; mY += stY; side = 1; }
            if (mX < 0 || mX >= MAP_SIZE || mY < 0 || mY >= MAP_SIZE) { hit = 1; break; }
            uint8_t cell = worldMap[currentFloor][mX][mY];

            if (cell == 10 && !rampHit) {
                rampHit = 1;
                rampDist = max(0.1f, (side == 0) ? (sDX - dDX) : (sDY - dDY));
                rampFrac = constrain((mX - 38.0f) / 5.0f, 0.1f, 1.0f);
                if (currentFloor == 1) rampFrac = 1.0f - rampFrac;
            }
            // Cua tu dong Mall (12): Tu dong mo ra khi nguoi choi den gan (< 2.5 o)!
            if (cell == 12) {
                float dDoor = sqrtf((posX - mX - 0.5f) * (posX - mX - 0.5f) + (posY - mY - 0.5f) * (posY - mY - 0.5f));
                if (dDoor >= 2.6f) hit = 12; // Dong kin khi o xa, mo toang khi lai gan!
            } else if (cell != 0 && cell != 4 && cell != 7 && cell != 10) {
                hit = cell;
            }
            if (x == tftWidth / 2 && cell == 7 && (sDX < 2.2f || sDY < 2.2f)) { lookObj = 7; lookMX = mX; lookMY = mY; }
            steps++;
        }

        float dist = max(0.1f, (side == 0) ? (sDX - dDX) : (sDY - dDY));
        zBuffer[x] = zBuffer[x + 1] = dist;
        if (x == tftWidth / 2 && dist < 2.3f && (hit == 6 || hit == 8)) { lookObj = hit; lookMX = mX; lookMY = mY; }
        if (!hit && !rampHit) continue;

        if (hit) {
            float wX = (side == 0) ? (posY + dist * rDY) : (posX + dist * rDX); wX -= floorf(wX);
            int tx = (int)(wX * 16.0f), lH = (int)(vH / dist);
            int dS = max(0, -lH / 2 + vH / 2 + pOff), dE = min(vH - 1, lH / 2 + vH / 2 + pOff), len = dE - dS;
            if (len > 0) {
                uint16_t bc = NB_GRAY;
                if (hit == 1) bc = (currentFloor == 0) ? ((tx == 0 || tx == 8) ? NB_DARKGRAY : 0x528A) : ((tx == 0 || tx == 8) ? 0x018B : NB_BLUE);
                else if (hit == 2) bc = (currentFloor == 0) ? ((tx >= 4 && tx <= 11) ? NB_BLACK : NB_BLUE) : ((tx % 4 == 0) ? NB_BROWN : NB_WOOD);
                else if (hit == 3) bc = (tx % 4 < 2) ? NB_YELLOW : NB_BLACK;
                else if (hit == 6) bc = (tx == 12) ? NB_YELLOW : NB_GREEN;
                else if (hit == 8) bc = ((tx >= 5 && tx <= 10)) ? (blackout ? NB_RED : NB_CYAN) : NB_DARKGRAY;
                else if (hit == 9) bc = ((tx >= 5 && tx <= 10)) ? NB_GREEN : NB_DARKGRAY;
                else if (hit == 12) bc = (tx == 0 || tx == 7 || tx == 8 || tx == 15) ? NB_WHITE : NB_CYAN; // Cua kinh tu dong nn_mall

                // Vẽ cột tường theo từng đoạn dọc nhỏ hoặc truyền camX vào shadeCol
                uint16_t shaded = shadeCol(bc, dist, side == 1, camX, 0.0f);
                spr.fillRect(x, dS, 2, len, shaded);
                

                if (dist < 2.3f && (hit == 6 || (hit == 8 && blackout)) && mX == lookMX && mY == lookMY) {
                    uint16_t glow = (hit == 8) ? NB_YELLOW : NB_WHITE;
                    if (tx == 0 || tx == 15) spr.fillRect(x, dS, 2, len, glow);
                    spr.drawFastHLine(x, dS, 2, glow); spr.drawFastHLine(x, dE, 2, glow);
                }
            }
        }
        if (rampHit && (!hit || rampDist < dist)) {
            int rLH = (int)(vH / rampDist), rBottom = min(vH - 1, rLH / 2 + vH / 2 + pOff);
            int rHeight = max(4, (int)(rLH * rampFrac)), rTop = max(0, rBottom - rHeight), drawLen = rBottom - rTop;
            if (drawLen > 0) {
                uint16_t rBg = shadeCol(0x3186, rampDist, side == 1, camX, 0.0f);
                if (rBg != NB_BLACK) spr.fillRect(x, rTop, 2, drawLen, rBg);
                uint16_t edgeCol = shadeCol((currentFloor == 0) ? NB_CYAN : NB_ORANGE, rampDist, false, camX, 0.0f);
                if (edgeCol != NB_BLACK) spr.fillRect(x, rTop, 2, 2, edgeCol);
            
            }
        }
    }
    int ord[MAX_BOTS] = {0, 1, 2, 3}; float dSq[MAX_BOTS], minD = 99.0f;
    for (int i = 0; i < MAX_BOTS; i++) {
        dSq[i] = (bots[i].floor == currentFloor) ? ((posX - bots[i].x) * (posX - bots[i].x) + (posY - bots[i].y) * (posY - bots[i].y)) : 9999.0f;
        float d = sqrtf(dSq[i]); if (d < minD) minD = d;
    }
    for (int i = 0; i < MAX_BOTS - 1; i++) for (int j = i + 1; j < MAX_BOTS; j++) if (dSq[ord[i]] < dSq[ord[j]]) { int t = ord[i]; ord[i] = ord[j]; ord[j] = t; }
    for (int i = 0; i < MAX_BOTS; i++) {
        int id = ord[i]; if (bots[id].floor != currentFloor) continue;
        float sx = bots[id].x - posX, sy = bots[id].y - posY, inv = 1.0f / (planeX * dirY - dirX * planeY);
        float tx = inv * (dirY * sx - dirX * sy), ty = inv * (-planeY * sx + planeX * sy);
        if (ty > 0.15f && ty < 20.0f) {
            int scX = (int)((tftWidth / 2) * (1 + tx / ty)), sH = abs((int)(vH / ty));
            drawBot(bots[id].type, scX - sH / 2, vH / 2 - sH / 2 + pOff, sH, sH, ty);
        }
    }

    // Vẽ Tâm ngắm chữ thập (+) chính giữa màn hình
    int cx = tftWidth / 2, cy = vH / 2;
    spr.drawFastHLine(cx - 4, cy, 9, flashlightOn ? NB_WHITE : NB_GRAY);
    spr.drawFastVLine(cx, cy - 4, 9, flashlightOn ? NB_WHITE : NB_GRAY);

    if (repairProg > 0) {
        int bw = 80, bx = cx - 40, by = cy - 16;
        spr.drawRect(bx - 2, by - 2, bw + 4, 14, NB_WHITE); spr.fillRect(bx, by, (bw * repairProg) / 100, 10, NB_YELLOW);
        spr.setTextColor(NB_WHITE); spr.setCursor(bx + 6, by + 16); spr.printf("SUA HOP %d/3...", fixedBoxes + 1);
    } else if (lookObj == 6 || lookObj == 7) {
        spr.setTextColor(NB_WHITE); spr.setCursor(cx - 42, vH - 12); spr.print("[DUOI]: MO/DONG CUA");
    } else if (lookObj == 8 && blackout) {
        spr.setTextColor(NB_YELLOW); spr.setCursor(cx - 45, vH - 12); spr.print("[GIU DUOI]: SUA DIEN");
    }

    // Minimap 48x48 thu gon (24x24px, ti le 2 o = 1 pixel)
    int mmX = tftWidth - 27, mmY = 3; spr.fillRect(mmX - 1, mmY - 1, 26, 26, NB_BLACK); spr.drawRect(mmX - 1, mmY - 1, 26, 26, NB_GRAY);
    for (int r = 0; r < MAP_SIZE; r += 2) for (int c = 0; c < MAP_SIZE; c += 2) {
        uint8_t cell = worldMap[currentFloor][r][c];
        if (cell) spr.drawPixel(mmX + c / 2, mmY + r / 2, (cell == 4 || cell == 6 || cell == 7) ? NB_GREEN : (cell == 8) ? NB_RED : (cell == 10 || cell == 12) ? NB_CYAN : NB_DARKGRAY);
    }
    spr.fillRect(mmX + (int)posY / 2, mmY + (int)posX / 2, 2, 2, NB_YELLOW);
    for (int i = 0; i < MAX_BOTS; i++) if (bots[i].floor == currentFloor) spr.fillRect(mmX + (int)bots[i].y / 2, mmY + (int)bots[i].x / 2, 2, 2, NB_RED);

    spr.fillRect(0, vH, tftWidth, 12, NB_BLACK); spr.setTextSize(1); spr.setTextColor(NB_WHITE, NB_BLACK); spr.setCursor(3, vH + 2); spr.printf("T%d %ds", currentFloor + 1, surviveSec);
    spr.setCursor(54, vH + 2);
    if (inSafeZone) { spr.setTextColor(NB_GREEN, NB_BLACK); spr.print("[SAFE ROOM]"); }
    else if (blackout) { spr.setTextColor(NB_RED, NB_BLACK); spr.printf("DIEN:%d/3", fixedBoxes); }
    else if (bhopCombo > 0) { spr.setTextColor(NB_YELLOW, NB_BLACK); spr.printf("BHOP x%d", bhopCombo); }
    else { spr.setTextColor(flashlightOn ? NB_CYAN : NB_GRAY, NB_BLACK); spr.print(flashlightOn ? "DEN:BAT" : "DEN:TAT"); }
    if (escHoldProg > 0) { int bw = tftWidth - 40; spr.fillRect(18, 20, bw + 4, 16, NB_BLACK); spr.drawRect(18, 20, bw + 4, 16, NB_RED); spr.fillRect(20, 22, (bw * escHoldProg) / 100, 12, NB_RED); }
    tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer());
}

void nextbot_setup() {
    if (!sprReady) { spr.setColorDepth(16); spr.createSprite(tftWidth, tftHeight); sprReady = true; }
    loadBotImagesFromSD(); nbState = NB_START; spr.fillSprite(NB_BLACK); spr.fillRect(8, 6, tftWidth - 16, 20, NB_RED);
    spr.setTextSize(1); spr.setTextColor(NB_WHITE, NB_RED); spr.setCursor(tftWidth / 2 - 48, 12); spr.print("NICO'S NEXTBOTS 3D");
    spr.setTextColor(NB_WHITE, NB_BLACK);
    spr.setCursor(8, 34); spr.print("- OK: Chay | Trai/Phai: Quay"); spr.setCursor(8, 46); spr.print("- Tren: Nhay | Duoi: Den/Tuong tac");
    spr.setCursor(8, 58); spr.print("- Doc cuoi bai: Len Tang 2 nn_mall"); spr.setCursor(8, 70); spr.print("- Mat dien: Sua du 3/3 hop dien");
    spr.setTextColor(NB_GREEN, NB_BLACK); spr.setCursor(8, tftHeight - 14); spr.print("Bam OK de bat dau!");
    tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer()); nextbot_loop();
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
        if (nbState == NB_START || nbState == NB_OVER) { if (check(SelPress)) { nbSfx("jump", 900, 40); resetNb(); } delay(1); continue; }
        surviveSec = (now - startTime) / 1000;
        if (!blackout && now >= nextBlackoutTime) {
            blackout = true; fixedBoxes = 0;
            worldMap[0][12][18] = worldMap[0][30][12] = worldMap[1][18][23] = 8;
            nbSfx("alert", 160, 250);
        }

        bool dn = nbDown();
        if (dn) {
            if (lookObj == 8 && blackout && lookMX >= 0) {
                repairProg = min(100, repairProg + 3);
                if (repairProg >= 100) {
                    worldMap[currentFloor][lookMX][lookMY] = 9;
                    fixedBoxes++; repairProg = 0; nbSfx("jump", 900 + fixedBoxes * 150, 80);
                    if (fixedBoxes >= 3) { blackout = false; nextBlackoutTime = now + 45000; }
                }
            } else if (!dnLk) {
                dnLk = true;
                if ((lookObj == 6 || lookObj == 7) && lookMX >= 0) { worldMap[currentFloor][lookMX][lookMY] = (lookObj == 6) ? 7 : 6; nbSfx("jump", 500, 35); }
                else { flashlightOn = !flashlightOn; nbSfx("jump", flashlightOn ? 800 : 400, 20); }
            }
        } else { dnLk = false; repairProg = 0; }

        float rot = nbLeft() ? -0.22f : (nbRight() ? 0.22f : 0.0f);
        if (rot != 0.0f) { float odx = dirX, opx = planeX; dirX = dirX * cosf(rot) - dirY * sinf(rot); dirY = odx * sinf(rot) + dirY * cosf(rot); planeX = planeX * cosf(rot) - planeY * sinf(rot); planeY = opx * sinf(rot) + planeY * cosf(rot); }
        bool up = nbUp();
        if (up && !upLk && jumpZ == 0.0f) { upLk = true; jumpVel = 0.14f; bhopCombo = (now - landTime < 380) ? min(5, bhopCombo + 1) : 1; nbSfx("jump", 600 + bhopCombo * 120, 25); }
        else if (!up) upLk = false;
        if (jumpZ > 0.0f || jumpVel != 0.0f) { jumpZ += jumpVel; jumpVel -= 0.018f; if (jumpZ <= 0.0f) { jumpZ = 0; jumpVel = 0; landTime = now; } }
        else if (now - landTime > 420) bhopCombo = 0;

        float spd = 0.095f + bhopCombo * 0.025f;
        if (nbOk()) {
            float nx = posX + dirX * spd, ny = posY + dirY * spd;
            uint8_t cx = worldMap[currentFloor][(int)nx][(int)posY], cy = worldMap[currentFloor][(int)posX][(int)ny];
            // Cho phep di qua san (0), SafeZone (4), Cua mo (7), Doc (10) va Cua tu dong Mall (12)
            if (cx == 0 || cx == 4 || cx == 7 || cx == 10 || cx == 12) posX = nx;
            if (cy == 0 || cy == 4 || cy == 7 || cy == 10 || cy == 12) posY = ny;
        }
        int pr = (int)posX, pc = (int)posY;
        if (pr >= 38 && pr <= 43 && pc >= 22 && pc <= 25) {
            playerZ = constrain((posX - 38.0f) / 5.0f, 0.0f, 1.0f);
            currentFloor = (playerZ >= 0.5f) ? 1 : 0;
        } else { playerZ = (currentFloor == 1) ? 1.0f : 0.0f; }
        inSafeZone = (worldMap[currentFloor][(int)posX][(int)posY] == 4);

        float nearD = 99.0f;
        for (int i = 0; i < MAX_BOTS; i++) {
            if (bots[i].floor != currentFloor && (surviveSec % 6 == 0)) bots[i].floor = currentFloor;
            if (bots[i].floor != currentFloor) continue;
            float dx = posX - bots[i].x, dy = posY - bots[i].y, d = sqrtf(dx * dx + dy * dy); if (d < nearD) nearD = d;
            float bSpd = bots[i].speed + min(0.045f, surviveSec * 0.0005f);
            if (d > 0.05f) {
                int bestDir = -1; float bestScore = inSafeZone ? -9999.0f : 9999.0f;
                for (int k = 0; k < 8; k++) {
                    float nx = bots[i].x + dir8X[k] * bSpd, ny = bots[i].y + dir8Y[k] * bSpd;
                    uint8_t bc = worldMap[currentFloor][(int)nx][(int)ny];
                    if (bc == 0 || bc == 12) { // Bot cung co the di qua cua tu dong Mall (12)
                        float nd = sqrtf((posX - nx) * (posX - nx) + (posY - ny) * (posY - ny));
                        if ((!inSafeZone && nd < bestScore) || (inSafeZone && nd > bestScore)) { bestScore = nd; bestDir = k; }
                    }
                }
                if (bestDir != -1) { bots[i].x += dir8X[bestDir] * bSpd; bots[i].y += dir8Y[bestDir] * bSpd; }
            }
            if (d < 0.48f && !inSafeZone) {
                nbState = NB_OVER; nbSfx("jumpscare", 180, 350); spr.fillSprite(NB_DARKRED); drawBot(bots[i].type, tftWidth / 2 - 36, 8, 72, 72, 0.1f);
                spr.setTextColor(NB_WHITE, NB_DARKRED); spr.setCursor(tftWidth / 2 - 42, tftHeight - 28); spr.print("BAN DA BI BAT!");
                spr.setTextColor(NB_YELLOW, NB_DARKRED); spr.setCursor(tftWidth / 2 - 48, tftHeight - 16); spr.printf("SONG SOT: %d GIAY", surviveSec);
                tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer()); break;
            }
        }
             if (nbState == NB_PLAY && nearD < 4.8f && !inSafeZone && (now - lastBeep > (unsigned long)(nearD * 150))) { lastBeep = now; nbSfx("alert", 320, 20); }
            if (nbState == NB_PLAY) render3D();
             delay(1);
}
}
