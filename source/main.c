#include <nds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "pikachu.h"
#include "charmander.h"
#include "bulbasaur.h"
#include "squirtle.h"

#if __has_include(<fat.h>)
#include <fat.h>
#define HAS_FAT 1
#else
#define HAS_FAT 0
#endif

#define SAVE_MAGIC   0x504B4944u /* "PKID" */
#define SAVE_VERSION 2u
#define SAVE_PATH    "/pokemon_idle.sav"

#define MON_PIKACHU    0u
#define MON_CHARMANDER 1u
#define MON_BULBASAUR  2u
#define MON_SQUIRTLE   3u
#define MON_TOTAL      4u

typedef struct {
    const char* name;
    const char* shortTag;
    u32 hpPercent;     /* 레벨 디자인용 체력 배율 (100 = 1.0배) */
    u32 goldPercent;   /* 레벨 디자인용 보상 배율 (100 = 1.0배) */
    const void* tiles;
    u32 tilesLen;
    const void* pal;
    u32 palLen;
} PokemonSpec;

/* 여기 숫자(hpPercent, goldPercent)만 바꾸면 바로 레벨 밸런싱 가능 */
static const PokemonSpec MON_DB[MON_TOTAL] = {
    { "PIKACHU",    "P", 100, 100, pikachuTiles,    pikachuTilesLen,    pikachuPal,    pikachuPalLen    },
    { "CHARMANDER", "C", 100, 100, charmanderTiles, charmanderTilesLen, charmanderPal, charmanderPalLen },
    { "BULBASAUR",  "B", 115, 110, bulbasaurTiles,  bulbasaurTilesLen,  bulbasaurPal,  bulbasaurPalLen  },
    { "SQUIRTLE",   "S", 130, 125, squirtleTiles,   squirtleTilesLen,   squirtlePal,   squirtlePalLen   }
};

/* 상단 야생 로테이션 순서: 파이리 -> 이상해씨 -> 꼬부기 */
static const u32 WILD_ROTATION[] = {
    MON_CHARMANDER,
    MON_BULBASAUR,
    MON_SQUIRTLE
};
#define WILD_ROT_COUNT (sizeof(WILD_ROTATION) / sizeof(WILD_ROTATION[0]))

typedef struct {
    u32 magic;
    u32 version;
    u32 money;
    u32 stage;
    u32 killsInStage;
    u32 wildRotIdx;
    u32 atkLv;
    u32 buddyLv;
    u32 dexCount;
    u32 caughtMask;     /* bit0:피카츄, bit1:파이리, bit2:이상해씨, bit3:꼬부기 */
    u32 activePartner;  /* 하단에 표시되는 내 포켓몬 ID */
    u32 totalTaps;
    u32 lastTimestamp;
} SaveData;

static SaveData gSave;
static bool gFatReady = false;

static u32 gEnemyMaxHp = 20;
static u32 gEnemyHp = 20;
static u32 gWildMonId = MON_CHARMANDER;

static u16* gWildGfx = NULL;
static u16* gPartnerGfx = NULL;
static bool gNeedWildReload = true;
static bool gNeedPartnerReload = true;

static char gLogMsg[32] = "Welcome to Pokemon Idle DS!";
static char gOfflineMsg[32] = "";
static u32 gFrameCount = 0;
static u32 gHitFlash = 0;
static u32 gPartnerHop = 0;
static bool gDirty = true;

static u32 countCaughtSpecies(void) {
    u32 c = 0;
    for (u32 i = 0; i < MON_TOTAL; i++) {
        if (gSave.caughtMask & (1u << i)) c++;
    }
    return c;
}

static u32 getTapDamage(void) {
    u32 base = 2 + gSave.atkLv * 3;
    u32 bonus = (base * (gSave.dexCount * 15)) / 100;
    return base + bonus;
}

static u32 getAutoDps(void) {
    u32 base = 1 + gSave.buddyLv * 4;
    u32 bonus = (base * (gSave.dexCount * 15)) / 100;
    return base + bonus;
}

static u32 getAtkCost(void) {
    return 15 + gSave.atkLv * 18 + (gSave.atkLv * gSave.atkLv * 2);
}

static u32 getBuddyCost(void) {
    return 25 + gSave.buddyLv * 25 + (gSave.buddyLv * gSave.buddyLv * 3);
}

static u32 getBallCost(void) {
    return 60 + gSave.dexCount * 85;
}

static void applyWildSprite(void) {
    const PokemonSpec* m = &MON_DB[gWildMonId];
    dmaCopy(m->pal, SPRITE_PALETTE, m->palLen);
    dmaCopy(m->tiles, gWildGfx, m->tilesLen);
    gNeedWildReload = false;
}

static void applyPartnerSprite(void) {
    if (gSave.activePartner >= MON_TOTAL) {
        gSave.activePartner = MON_PIKACHU;
    }
    const PokemonSpec* m = &MON_DB[gSave.activePartner];
    dmaCopy(m->pal, SPRITE_PALETTE_SUB, m->palLen);
    dmaCopy(m->tiles, gPartnerGfx, m->tilesLen);
    gNeedPartnerReload = false;
}

static void spawnWild(void) {
    gWildMonId = WILD_ROTATION[gSave.wildRotIdx % WILD_ROT_COUNT];
    const PokemonSpec* m = &MON_DB[gWildMonId];

    u32 baseHp = 20 + (gSave.stage - 1) * 18 + (gSave.stage * gSave.stage * 2);
    gEnemyMaxHp = (baseHp * m->hpPercent) / 100u;
    if (gEnemyMaxHp < 10u) gEnemyMaxHp = 10u;
    gEnemyHp = gEnemyMaxHp;
    gNeedWildReload = true;
}

static void initDefaultSave(void) {
    memset(&gSave, 0, sizeof(gSave));
    gSave.magic = SAVE_MAGIC;
    gSave.version = SAVE_VERSION;
    gSave.money = 0;
    gSave.stage = 1;
    gSave.killsInStage = 0;
    gSave.wildRotIdx = 0;
    gSave.atkLv = 1;
    gSave.buddyLv = 1;
    gSave.dexCount = 1;
    gSave.caughtMask = (1u << MON_PIKACHU); /* 기본 보유: 피카츄 */
    gSave.activePartner = MON_PIKACHU;
    gSave.totalTaps = 0;
    gSave.lastTimestamp = (u32)time(NULL);
}

static bool saveGame(bool silent) {
    if (!gFatReady) {
        if (!silent) {
            snprintf(gLogMsg, sizeof(gLogMsg), "No SD/FAT: RAM mode only");
        }
        return false;
    }
    gSave.lastTimestamp = (u32)time(NULL);
    FILE* f = fopen(SAVE_PATH, "wb");
    if (!f) {
        if (!silent) {
            snprintf(gLogMsg, sizeof(gLogMsg), "Save failed!");
        }
        return false;
    }
    fwrite(&gSave, sizeof(SaveData), 1, f);
    fclose(f);
    if (!silent) {
        snprintf(gLogMsg, sizeof(gLogMsg), "Saved to SD card!");
    }
    return true;
}

static void loadGame(void) {
    initDefaultSave();
    if (!gFatReady) return;

    FILE* f = fopen(SAVE_PATH, "rb");
    if (!f) return;

    SaveData temp;
    size_t readCount = fread(&temp, sizeof(SaveData), 1, f);
    fclose(f);

    if (readCount == 1 && temp.magic == SAVE_MAGIC && temp.version == SAVE_VERSION) {
        gSave = temp;
        if (gSave.stage == 0) gSave.stage = 1;
        if (gSave.atkLv == 0) gSave.atkLv = 1;
        if (gSave.buddyLv == 0) gSave.buddyLv = 1;
        gSave.caughtMask |= (1u << MON_PIKACHU);
        if (gSave.activePartner >= MON_TOTAL || !(gSave.caughtMask & (1u << gSave.activePartner))) {
            gSave.activePartner = MON_PIKACHU;
        }

        u32 now = (u32)time(NULL);
        if (now > gSave.lastTimestamp) {
            u32 elapsed = now - gSave.lastTimestamp;
            if (elapsed > 86400u) elapsed = 86400u;
            if (elapsed >= 10u) {
                u32 reward = (elapsed * getAutoDps()) / 2u;
                if (reward < 5u) reward = 5u;
                gSave.money += reward;
                snprintf(gOfflineMsg, sizeof(gOfflineMsg), "OFFLINE +%luP (%lus)",
                         (unsigned long)reward, (unsigned long)elapsed);
            }
        }
        snprintf(gLogMsg, sizeof(gLogMsg), "Loaded save from SD!");
    }
}

static void dealDamage(u32 dmg) {
    if (dmg >= gEnemyHp) {
        const PokemonSpec* m = &MON_DB[gWildMonId];
        u32 baseReward = 10 + gSave.stage * 7;
        u32 reward = (baseReward * m->goldPercent) / 100u;
        gSave.money += reward;
        gSave.killsInStage++;
        gSave.wildRotIdx = (gSave.wildRotIdx + 1u) % WILD_ROT_COUNT;

        if (gSave.killsInStage >= 5) {
            gSave.killsInStage = 0;
            gSave.stage++;
            snprintf(gLogMsg, sizeof(gLogMsg), "STAGE %lu CLEAR! +%luP",
                     (unsigned long)(gSave.stage - 1), (unsigned long)reward);
        } else {
            snprintf(gLogMsg, sizeof(gLogMsg), "Defeated %s! +%luP",
                     m->name, (unsigned long)reward);
        }
        spawnWild();
    } else {
        gEnemyHp -= dmg;
    }
    gDirty = true;
}

static void drawHpBar(char* out, u32 hp, u32 maxHp, int width) {
    int filled = 0;
    if (maxHp > 0) {
        filled = (int)((hp * (u32)width) / maxHp);
        if (hp > 0 && filled == 0) filled = 1;
        if (filled > width) filled = width;
    }
    out[0] = '[';
    for (int i = 0; i < width; i++) {
        out[i + 1] = (i < filled) ? '#' : '-';
    }
    out[width + 1] = ']';
    out[width + 2] = '\0';
}

static void renderTop(PrintConsole* top) {
    consoleSelect(top);
    iprintf("\x1b[0;0H");

    iprintf("\x1b[33m== POKEMON IDLE DS (DEMO) ==\x1b[39m   \n");
    iprintf("STAGE: %-3lu (%lu/5)  DEX: %-3lu   \n",
            (unsigned long)gSave.stage,
            (unsigned long)gSave.killsInStage,
            (unsigned long)gSave.dexCount);
    iprintf("MONEY: \x1b[32m%-10lu P\x1b[39m           \n", (unsigned long)gSave.money);
    iprintf("------------------------------\n");

    const PokemonSpec* w = &MON_DB[gWildMonId];
    iprintf("WILD: %-12s (%lu/3)       \n",
            w->name, (unsigned long)((gSave.wildRotIdx % WILD_ROT_COUNT) + 1u));
    for (int i = 0; i < 8; i++) {
        iprintf("                              \n");
    }

    char bar[24];
    drawHpBar(bar, gEnemyHp, gEnemyMaxHp, 18);
    iprintf("HP: %s\n", bar);
    iprintf("    %-6lu / %-6lu           \n",
            (unsigned long)gEnemyHp, (unsigned long)gEnemyMaxHp);

    iprintf("------------------------------\n");
    iprintf("MY TEAM: %-10s (Lv.%-3lu) \n",
            MON_DB[gSave.activePartner].name, (unsigned long)gSave.atkLv);
    iprintf("TAP DMG: %-6lu AUTO: %-5lu/s \n",
            (unsigned long)getTapDamage(), (unsigned long)getAutoDps());
    iprintf("DEX BONUS: +%lu%% ALL DMG      \n",
            (unsigned long)(gSave.dexCount * 15));
    iprintf("------------------------------\n");

    if (gOfflineMsg[0] != '\0') {
        iprintf("\x1b[33m%-30s\x1b[39m\n", gOfflineMsg);
    } else {
        time_t now = time(NULL);
        struct tm* t = localtime(&now);
        if (t) {
            iprintf("RTC: %04d-%02d-%02d %02d:%02d:%02d     \n",
                    t->tm_year + 1900, t->tm_mon + 1, t->tm_mday,
                    t->tm_hour, t->tm_min, t->tm_sec);
        } else {
            iprintf("RTC: ACTIVE                   \n");
        }
    }
    iprintf("\x1b[32m> %-28s\x1b[39m", gLogMsg);
}

static void renderBottom(PrintConsole* bottom) {
    consoleSelect(bottom);
    iprintf("\x1b[0;0H");

    iprintf("\x1b[36m  [ MY PARTNER & CONTROLS ]   \x1b[39m\n");

    /* 좌측(col 0..9, row 1..8)은 하단 포켓몬 64x64 스프라이트 영역 */
    iprintf("          +------------------+\n");
    iprintf("          | MY: %-10s   |\n", MON_DB[gSave.activePartner].name);
    iprintf("          | CAUGHT: %lu/%lu (L/R)|\n",
            (unsigned long)countCaughtSpecies(), (unsigned long)MON_TOTAL);
    iprintf("          +------------------+\n");
    iprintf("          +------------------+\n");
    iprintf("          | \x1b[33mTAP ATTACK! (A)\x1b[39m  |\n");
    iprintf("          |   DMG: %-6lu    |\n", (unsigned long)getTapDamage());
    iprintf("          +------------------+\n");
    iprintf("                              \n");

    u32 atkCost = getAtkCost();
    u32 budCost = getBuddyCost();
    const char* c1 = (gSave.money >= atkCost) ? "\x1b[32m" : "\x1b[37m";
    const char* c2 = (gSave.money >= budCost) ? "\x1b[32m" : "\x1b[37m";

    iprintf(" +------------+ +------------+\n");
    iprintf(" |%s LV UP (X)  \x1b[39m| |%s AUTO (Y)   \x1b[39m|\n", c1, c2);
    iprintf(" | Lv.%-3lu     | | Lv.%-3lu     |\n",
            (unsigned long)gSave.atkLv, (unsigned long)gSave.buddyLv);
    iprintf(" | %-6luP    | | %-6luP    |\n",
            (unsigned long)atkCost, (unsigned long)budCost);
    iprintf(" +------------+ +------------+\n");
    iprintf("                              \n");

    u32 ballCost = getBallCost();
    const char* c3 = (gSave.money >= ballCost) ? "\x1b[32m" : "\x1b[37m";

    iprintf(" +------------+ +------------+\n");
    iprintf(" |%s CATCH (B)  \x1b[39m| | \x1b[36mSAVE (ST)\x1b[39m  |\n", c3);
    iprintf(" | +15%% DMG   | | Write SD   |\n");
    iprintf(" | %-6luP    | | %-10s |\n",
            (unsigned long)ballCost, gFatReady ? "SD: OK" : "RAM ONLY");
    iprintf(" +------------+ +------------+\n");
    iprintf("                              \n");

    iprintf(" TEAM:");
    for (u32 i = 0; i < MON_TOTAL; i++) {
        bool owned = (gSave.caughtMask & (1u << i)) != 0;
        bool active = (gSave.activePartner == i);
        if (active) {
            iprintf(" \x1b[33m[%s]\x1b[39m", MON_DB[i].shortTag);
        } else if (owned) {
            iprintf(" \x1b[32m[%s]\x1b[39m", MON_DB[i].shortTag);
        } else {
            iprintf(" [.]");
        }
    }
    iprintf("        ");
}

static void cyclePartner(int dir) {
    u32 cur = gSave.activePartner;
    for (u32 step = 0; step < MON_TOTAL; step++) {
        cur = (u32)((int)cur + dir + (int)MON_TOTAL) % MON_TOTAL;
        if (gSave.caughtMask & (1u << cur)) {
            if (cur != gSave.activePartner) {
                gSave.activePartner = cur;
                gNeedPartnerReload = true;
                gPartnerHop = 6;
                snprintf(gLogMsg, sizeof(gLogMsg), "Partner -> %s!", MON_DB[cur].name);
            } else {
                gPartnerHop = 6;
                snprintf(gLogMsg, sizeof(gLogMsg), "Catch more to swap!");
            }
            gDirty = true;
            return;
        }
    }
}

static void actionAttack(void) {
    gSave.totalTaps++;
    gHitFlash = 6;
    gPartnerHop = 4;
    dealDamage(getTapDamage());
}

static void actionUpgradeAtk(void) {
    u32 cost = getAtkCost();
    if (gSave.money >= cost) {
        gSave.money -= cost;
        gSave.atkLv++;
        snprintf(gLogMsg, sizeof(gLogMsg), "Attack Lv.%lu!", (unsigned long)gSave.atkLv);
    } else {
        snprintf(gLogMsg, sizeof(gLogMsg), "Need %luP for Lv Up!", (unsigned long)cost);
    }
    gDirty = true;
}

static void actionUpgradeBuddy(void) {
    u32 cost = getBuddyCost();
    if (gSave.money >= cost) {
        gSave.money -= cost;
        gSave.buddyLv++;
        snprintf(gLogMsg, sizeof(gLogMsg), "Auto DPS Lv.%lu!", (unsigned long)gSave.buddyLv);
    } else {
        snprintf(gLogMsg, sizeof(gLogMsg), "Need %luP for Auto!", (unsigned long)cost);
    }
    gDirty = true;
}

static void actionCatch(void) {
    u32 cost = getBallCost();
    if (gSave.money >= cost) {
        gSave.money -= cost;
        gSave.dexCount++;
        bool isNew = !(gSave.caughtMask & (1u << gWildMonId));
        gSave.caughtMask |= (1u << gWildMonId);
        if (isNew) {
            snprintf(gLogMsg, sizeof(gLogMsg), "NEW! Got %s!", MON_DB[gWildMonId].name);
        } else {
            snprintf(gLogMsg, sizeof(gLogMsg), "Caught %s! Dex:%lu",
                     MON_DB[gWildMonId].name, (unsigned long)gSave.dexCount);
        }
    } else {
        snprintf(gLogMsg, sizeof(gLogMsg), "Need %luP for Ball!", (unsigned long)cost);
    }
    gDirty = true;
}

int main(void) {
    videoSetMode(MODE_0_2D);
    videoSetModeSub(MODE_0_2D);

    /* 상단: BG(A) + 스프라이트(B) / 하단: BG(C) + 스프라이트(D) */
    vramSetBankA(VRAM_A_MAIN_BG);
    vramSetBankB(VRAM_B_MAIN_SPRITE);
    vramSetBankC(VRAM_C_SUB_BG);
    vramSetBankD(VRAM_D_SUB_SPRITE);

    oamInit(&oamMain, SpriteMapping_1D_128, false);
    oamInit(&oamSub, SpriteMapping_1D_128, false);

    gWildGfx = oamAllocateGfx(&oamMain, SpriteSize_64x64, SpriteColorFormat_256Color);
    gPartnerGfx = oamAllocateGfx(&oamSub, SpriteSize_64x64, SpriteColorFormat_256Color);

    PrintConsole topScreen;
    PrintConsole bottomScreen;

    consoleInit(&topScreen, 3, BgType_Text4bpp, BgSize_T_256x256, 31, 0, true, true);
    consoleInit(&bottomScreen, 3, BgType_Text4bpp, BgSize_T_256x256, 31, 0, false, true);

#if HAS_FAT
    gFatReady = fatInitDefault();
#else
    gFatReady = false;
#endif

    loadGame();
    spawnWild();
    applyWildSprite();
    applyPartnerSprite();

    renderTop(&topScreen);
    renderBottom(&bottomScreen);

    while (pmMainLoop()) {
        swiWaitForVBlank();

        if (gNeedWildReload) applyWildSprite();
        if (gNeedPartnerReload) applyPartnerSprite();

        /* 상단 야생 포켓몬: 피격 시 좌우 흔들림 */
        int wildX = (gHitFlash > 0) ? 98 : 96;
        oamSet(&oamMain, 0, wildX, 40, 0, 0,
               SpriteSize_64x64, SpriteColorFormat_256Color,
               gWildGfx, -1, false, false, false, false, false);

        /* 하단 내 포켓몬(피카츄 등): 공격/교체 시 살짝 점프 */
        int partnerY = (gPartnerHop > 0) ? 8 : 11;
        oamSet(&oamSub, 0, 12, partnerY, 0, 0,
               SpriteSize_64x64, SpriteColorFormat_256Color,
               gPartnerGfx, -1, false, false, false, false, false);

        oamUpdate(&oamMain);
        oamUpdate(&oamSub);

        gFrameCount++;

        if (gHitFlash > 0) {
            gHitFlash--;
            if (gHitFlash == 0) gDirty = true;
        }
        if (gPartnerHop > 0) {
            gPartnerHop--;
        }

        if (gFrameCount % 60 == 0) {
            dealDamage(getAutoDps());
            gDirty = true;
        }

        if (gFatReady && (gFrameCount % 1800 == 0)) {
            saveGame(true);
        }

        scanKeys();
        u32 down = keysDown();

        if (down & KEY_A)     actionAttack();
        if (down & KEY_X)     actionUpgradeAtk();
        if (down & KEY_Y)     actionUpgradeBuddy();
        if (down & KEY_B)     actionCatch();
        if (down & KEY_L)     cyclePartner(-1);
        if (down & KEY_R)     cyclePartner(1);
        if (down & KEY_START) { saveGame(false); gDirty = true; }

        if (down & KEY_TOUCH) {
            touchPosition touch;
            touchRead(&touch);
            if (touch.px > 0 || touch.py > 0) {
                int col = touch.px / 8;
                int row = touch.py / 8;

                if (row >= 1 && row <= 8 && col >= 0 && col <= 9) {
                    /* 하단 포켓몬 터치: 잡은 포켓몬 교체 */
                    cyclePartner(1);
                } else if (row >= 1 && row <= 4 && col >= 10 && col <= 29) {
                    /* 파트너 정보 박스 터치: 교체 */
                    cyclePartner(1);
                } else if (row >= 5 && row <= 8 && col >= 10 && col <= 29) {
                    /* 공격 버튼 터치 */
                    actionAttack();
                } else if (row >= 10 && row <= 14) {
                    if (col >= 1 && col <= 14) {
                        actionUpgradeAtk();
                    } else if (col >= 16 && col <= 29) {
                        actionUpgradeBuddy();
                    }
                } else if (row >= 16 && row <= 20) {
                    if (col >= 1 && col <= 14) {
                        actionCatch();
                    } else if (col >= 16 && col <= 29) {
                        saveGame(false);
                        gDirty = true;
                    }
                }
            }
        }

        if (gDirty) {
            renderTop(&topScreen);
            renderBottom(&bottomScreen);
            gDirty = false;
        }
    }

    saveGame(true);
    return 0;
}
