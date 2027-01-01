/* SteamNX: the fan-made ports list and how each port is started (ports.c),
 * run in an empty folder. cc -std=gnu11 -Isource test/ports_test.c source/ports.c */
#include "ports.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)
static void put(const char *p, const char *t, size_t n) { FILE *f = fopen(p, "wb"); if (f) { fwrite(t, 1, n, f); fclose(f); } }
static void mk(const char *p) { char b[600]; size_t i; snprintf(b, sizeof b, "%s", p); for (i = 1; b[i]; ++i) if (b[i] == '/') { b[i] = 0; mkdir(b, 0777); b[i] = '/'; } mkdir(b, 0777); }
int main(void)
{
    const struct port *fo = port_for(38400), *fo2 = port_for(38410), *pvz = port_for(3590), *sv = port_for(413150);
    char nro[600], args[1600], why[256];
    static char big[8719839];
    size_t i;
    CHECK(fo && fo2 && pvz && sv && !port_for(0) && !port_for(2200));
    for (i = 0; i < port_count(); ++i) {
        const struct port *p = port_at(i);
        CHECK(p->repo && strchr(p->repo, '/') && p->name && p->author && p->license);
        if (p->place != PORT_COMPUTER) {
            size_t k;
            CHECK(p->tag && p->asset && p->sha256 && strlen(p->sha256) == 64 && p->size);
            for (k = 0; k < 64; ++k) CHECK((p->sha256[k] >= '0' && p->sha256[k] <= '9') || (p->sha256[k] >= 'a' && p->sha256[k] <= 'f'));
        } else CHECK(p->built_nro && p->how && !p->asset);
    }
    /* where each NRO goes */
    CHECK(port_nro_path(fo, "sdmc:/switch/wine/drive_c/Steam/Fallout", nro, sizeof nro) && !strcmp(nro, "sdmc:/switch/wine/drive_c/Steam/Fallout/fallout-ce.nro"));
    CHECK(port_nro_path(pvz, "x", nro, sizeof nro) && !strcmp(nro, "sdmc:/switch/SteamNX/ports/3590/pvz-portable.nro"));
    CHECK(port_nro_path(sv, NULL, nro, sizeof nro) && !strcmp(nro, "sdmc:/switch/SVPC-NX/SVPC-NX.nro"));
    CHECK(!port_nro_path(fo, "", nro, sizeof nro));
    /* a file only counts once it was checked and has the listed size */
    mk("sdmc:/switch/wine/drive_c/Steam/Fallout 2");
    port_nro_path(fo2, "sdmc:/switch/wine/drive_c/Steam/Fallout 2", nro, sizeof nro);
    CHECK(!port_file_ok(fo2, nro));
    put(nro, big, sizeof big);
    CHECK(!port_file_ok(fo2, nro));
    CHECK(port_file_mark(fo2, nro) && port_file_ok(fo2, nro));
    put(nro, big, sizeof big - 1);
    CHECK(!port_file_ok(fo2, nro));
    put(nro, big, sizeof big);
    /* Fallout 2: its master.dat must be there, and its ini is written once */
    CHECK(!port_prepare(fo2, "sdmc:/switch/wine/drive_c/Steam/Fallout 2", nro, "sdmc:/switch/wine", args, sizeof args, why, sizeof why) && strstr(why, "master.dat"));
    put("sdmc:/switch/wine/drive_c/Steam/Fallout 2/master.dat", "x", 1);
    CHECK(port_prepare(fo2, "sdmc:/switch/wine/drive_c/Steam/Fallout 2", nro, "sdmc:/switch/wine", args, sizeof args, why, sizeof why));
    CHECK(!strcmp(args, "\"sdmc:/switch/wine/drive_c/Steam/Fallout 2/fallout2-ce.nro\""));
    {
        FILE *f = fopen("sdmc:/switch/wine/drive_c/Steam/Fallout 2/fallout2_nx.ini", "r");
        char l[64] = "";
        CHECK(f && fgets(l, sizeof l, f) && !strcmp(l, "[MAIN]\n"));
        if (f) fclose(f);
        put("sdmc:/switch/wine/drive_c/Steam/Fallout 2/fallout2_nx.ini", "[MAIN]\nmine\n", 12);
        CHECK(port_prepare(fo2, "sdmc:/switch/wine/drive_c/Steam/Fallout 2", nro, "sdmc:/switch/wine", args, sizeof args, why, sizeof why));
        f = fopen("sdmc:/switch/wine/drive_c/Steam/Fallout 2/fallout2_nx.ini", "r");
        CHECK(f && fgets(l, sizeof l, f) && fgets(l, sizeof l, f) && !strcmp(l, "mine\n")); /* the player's own is kept */
        if (f) fclose(f);
    }
    /* PvZ: told where the game and the saves are */
    mk("sdmc:/switch/wine/drive_c/Steam/Plants vs. Zombies");
    put("sdmc:/switch/wine/drive_c/Steam/Plants vs. Zombies/main.pak", "x", 1);
    CHECK(port_prepare(pvz, "sdmc:/switch/wine/drive_c/Steam/Plants vs. Zombies", "sdmc:/switch/SteamNX/ports/3590/pvz-portable.nro", "sdmc:/switch/wine", args, sizeof args, why, sizeof why));
    CHECK(!strcmp(args, "\"sdmc:/switch/SteamNX/ports/3590/pvz-portable.nro\" \"-resdir=sdmc:/switch/wine/drive_c/Steam/Plants vs. Zombies/\" "
                        "\"-savedir=sdmc:/switch/wine/drive_c/ProgramData/PopCap Games/PlantsVsZombies/\""));
    {
        struct stat st;
        CHECK(!stat("sdmc:/switch/wine/drive_c/ProgramData/PopCap Games/PlantsVsZombies", &st) && S_ISDIR(st.st_mode));
    }
    /* a quote would split the arguments */
    CHECK(!port_prepare(pvz, "sdmc:/a\"b", "n.nro", "sdmc:/switch/wine", args, sizeof args, why, sizeof why));
    /* a port made on a computer counts once it's there */
    CHECK(!port_file_ok(sv, "sdmc:/switch/SVPC-NX/SVPC-NX.nro"));
    mk("sdmc:/switch/SVPC-NX");
    put("sdmc:/switch/SVPC-NX/SVPC-NX.nro", "x", 1);
    CHECK(port_file_ok(sv, "sdmc:/switch/SVPC-NX/SVPC-NX.nro"));
    printf(fails ? "%d failed\n" : "ports tests passed\n", fails);
    return fails != 0;
}
