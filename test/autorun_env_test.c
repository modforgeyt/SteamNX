#include "autorun_env.h"
#include "perf.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
static void put(const char *p, const char *t){FILE*f=fopen(p,"wb");assert(f);fputs(t,f);fclose(f);}
static char *get(const char *p){static char b[8192];FILE*f=fopen(p,"rb");if(!f)return NULL;size_t n=fread(b,1,sizeof b-1,f);b[n]=0;fclose(f);return b;}
/* SteamNX 1.2.5 and 1.2.6: autorun_env.c and the Box64 side of perf.c, run in an empty folder.
 * cc -std=gnu11 -Isource test/autorun_env_test.c source/autorun_env.c source/perf.c */
int main(void){
  char name[64], why[300];
  /* a build name across the 1 MB chunk edge */
  for (int off = 1024*1024 - 30; off < 1024*1024 + 5; off += 7) {
    FILE *f=fopen("rt.nro","wb"); char *z=calloc(1,3*1024*1024); memcpy(z+off,"nx-wow64-dynarec-248",20); fwrite(z,1,3*1024*1024,f); fclose(f); free(z);
    unlink("cache.txt");
    assert(autorun_build("rt.nro","cache.txt",name,sizeof name)==AUTORUN_BOX64 && !strcmp(name,"nx-wow64-dynarec-248"));
    assert(autorun_build("rt.nro","cache.txt",name,sizeof name)==AUTORUN_BOX64 && !strcmp(name,"nx-wow64-dynarec-248")); /* from cache */
  }
  /* at the very end of the file */
  { FILE *f=fopen("rt.nro","wb"); char z[100]={0}; fwrite(z,1,50,f); fputs("nx-amd64-fex-2640",f); fclose(f); }
  unlink("cache.txt"); assert(autorun_build("rt.nro","cache.txt",name,sizeof name)==AUTORUN_FEX && !strcmp(name,"nx-amd64-fex-2640"));
  put("rt.nro","nothing here"); sleep(1); put("rt.nro","nothing here!"); /* size changes: cache not used */
  assert(autorun_build("rt.nro","cache.txt",name,sizeof name)==AUTORUN_UNKNOWN && !name[0]);
  assert(autorun_build("none.nro","cache.txt",name,sizeof name)==AUTORUN_NONE);
  put("rt.nro","xxnx-wow64-dynarec-yy"); unlink("cache.txt"); assert(autorun_build("rt.nro",NULL,name,sizeof name)==AUTORUN_UNKNOWN);
  /* readiness */
  system("rm -rf w && mkdir -p w/drive_c/windows/system32 w/drive_c/windows/syswow64 w/registry");
  assert(!autorun_ready("w",32,AUTORUN_BOX64,0,why,sizeof why)); puts(why);
  put("w/drive_c/windows/system32/ntdll.dll","x"); put("w/drive_c/windows/syswow64/ntdll.dll","x"); put("w/drive_c/windows/syswow64/kernel32.dll","x");
  assert(!autorun_ready("w",32,AUTORUN_BOX64,0,why,sizeof why) && strstr(why,"kernelbase.dll"));
  put("w/drive_c/windows/syswow64/kernelbase.dll","x");
  assert(autorun_ready("w",32,AUTORUN_BOX64,0,why,sizeof why) && !why[0]);
  assert(!autorun_ready("w",64,AUTORUN_BOX64,0,why,sizeof why) && strstr(why,"kernel32.dll"));
  assert(!autorun_ready("w",32,AUTORUN_FEX,0,why,sizeof why)); puts(why);
  assert(autorun_ready("w",32,AUTORUN_FEX,1,why,sizeof why));
  put("w/drive_c/windows/system32/libwow64fex.dll","x"); assert(autorun_ready("w",32,AUTORUN_FEX,0,why,sizeof why));
  put("w/drive_c/windows/syswow64/kernel32.dll",""); assert(!autorun_ready("w",32,AUTORUN_BOX64,0,why,sizeof why)); /* empty file */
  /* components */
  assert(!autorun_components_pending("w"));
  put("w/drive_c/windows/autorun-setup.exe","x"); assert(autorun_components_pending("w"));
  put("w/registry/components-1.done","version 1"); assert(!autorun_components_pending("w"));
  /* log names, as Autorun's open_game_log */
  assert(autorun_log_name("sdmc:/a/Quake 3 Arena/quake3.exe",name,sizeof name) && !strcmp(name,"quake3"));
  assert(autorun_log_name("x/My Game!.EXE",name,sizeof name) && !strcmp(name,"My-Game-"));
  assert(!autorun_log_name("x/",name,sizeof name));
  /* presets on a Box64 build */
  system("rm -rf g && mkdir g"); put("g/q.exe","MZ");
  perf_set_box64_only(1);
  struct perf_state s; char w2[200];
  assert(perf_read("g/q.exe",&s) && s.preset==PERF_DEFAULT && s.d3d==PERF_D3D_WINE);
  /* an old SteamNX's Fast file goes before Play: Fast is Autorun's own Box64 settings here */
  put("g/q.box64.txt","BOX64_DYNAREC_BIGBLOCK=3\nBOX64_DYNAREC_FORWARD=512\n");
  assert(perf_auto("g/q.exe",0)==1 && !get("g/q.box64.txt"));
  put("g/q.box64.txt","BOX64_DYNAREC_BIGBLOCK=3\nBOX64_DYNAREC_FORWARD=512\n");
  assert(perf_sync_box64("g/q.exe")==1 && !get("g/q.box64.txt"));
  assert(perf_read("g/q.exe",&s) && s.preset==PERF_FAST && !s.own_box64);
  assert(perf_set_preset("g/q.exe",PERF_LOW_MEMORY,w2,sizeof w2) && !strcmp(get("g/q.box64.txt"),"BOX64_DYNAREC_PURGE=1\n"));
  assert(perf_read("g/q.exe",&s) && s.preset==PERF_LOW_MEMORY);
  assert(perf_set_preset("g/q.exe",PERF_DEFAULT,w2,sizeof w2) && !get("g/q.box64.txt"));
  /* a preset picked on a FEX build, then played on a Box64 build: synced */
  perf_set_box64_only(0); assert(perf_set_preset("g/q.exe",PERF_COMPATIBLE,w2,sizeof w2) && !get("g/q.box64.txt"));
  perf_set_box64_only(1); assert(perf_sync_box64("g/q.exe")==1 && strstr(get("g/q.box64.txt"),"STRONGMEM=1")); assert(perf_sync_box64("g/q.exe")==0);
  /* the player's own Box64 file is never touched */
  put("g/q.box64.txt","BOX64_DYNAREC_BIGBLOCK=0\nMINE=1\n"); assert(perf_sync_box64("g/q.exe")==0 && strstr(get("g/q.box64.txt"),"MINE"));
  assert(perf_read("g/q.exe",&s) && s.preset==-1);
  /* DXVK on Box64 builds is d3d=dxvk */
  unlink("g/q.box64.txt");
  assert(perf_set_d3d("g/q.exe",PERF_D3D_DXVK) && strstr(get("g/q.wine-nx.txt"),"d3d=dxvk\n"));
  assert(perf_read("g/q.exe",&s) && s.d3d==PERF_D3D_DXVK);
  assert(perf_set_d3d("g/q.exe",PERF_D3D_WINE) && !strstr(get("g/q.wine-nx.txt"),"d3d="));
  assert(!perf_uses_box64("g/q.exe")); assert(perf_set_preset("g/q.exe",PERF_BOX64,w2,sizeof w2) && perf_uses_box64("g/q.exe"));
  puts("env and perf tests passed");
}
