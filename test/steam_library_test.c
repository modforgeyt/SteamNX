/* Library search test, run on a computer:
 *   cc -std=gnu11 -fsanitize=address,undefined -Isource/steam test/steam_library_test.c source/steam/steam_library.c source/steam/steam_wire.c -o /tmp/t && /tmp/t
 * 1.2.2 crashed here: a search with no text (NULL) once games arrived. */
#include "steam_library.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#define N 397
int main(void){
  static struct steam_game g[N], out[128]; struct steam_library l={g,N,1};
  size_t i,off=0,total=0,n,got=0;
  for(i=0;i<N;++i){g[i].app_id=1000+i;snprintf(g[i].name,sizeof g[i].name,"Game %zu%s",i,i==42?" Quake":"");g[i].installed=i%3==0;}
  /* the paging loop library_sync runs, with no search text (NULL as in 1.2.2, "" in 1.2.3) */
  const char *searches[]={NULL,""};
  for(int k=0;k<2;++k){off=0;got=0;
    for(;;){n=steam_library_page(&l,searches[k],off,out,128,&total);got+=n;off+=n;if(!n||off>=total)break;}
    assert(got==N&&total==N);}
  assert(steam_library_page(&l,"quake",0,out,128,&total)==1&&total==1&&out[0].app_id==1042);
  assert(steam_library_page(&l,"QUAKE",0,out,128,&total)==1);
  assert(steam_library_page(&l,"1042",0,out,128,&total)==1);
  assert(steam_library_page(&l,"zzz",0,out,128,&total)==0&&total==0);
  assert(steam_library_matches(&g[0],NULL)&&steam_library_matches(&g[0],""));
  puts("ok");return 0;}
