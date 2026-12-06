/* Frame geometry.tsv DRIVEA: (46,115)-(378,239), 640-column still, so a
 * 332 x 124 frame (initech-jzwqq). The IDB1 bytes are authored from the
 * published record layout, never from its encoder: a kind-4 root view and
 * its adjacent kind-7 size. The approved frame judgement requires ordinary
 * persisted state. */
#define main windows_suite_main
#include "test_finder_windows.c"
#undef main
int main(int argc, char **argv)
{
    static const uint8_t expected[56]={
        'I','D','B','1',1,0,2,0,
        4,0,0,0, 0,0,0,0,0,0,0,0,0,0,0,0,0, 46,0,115,0,0,0,0,
        7,0,0,0, 0,0,0,0,0,0,0,0,0,0,0,0,0, 332&255,332>>8,124,0,0,0,0
    };
    uint8_t bytes[57], saved[4096];
    static scene_t s;
    int slot=-1;
    CHECK(argc==2,"frame fixture path supplied");
    if(argc!=2) return TEST_SUMMARY("test-frame-desktop");
    FILE *f=fopen(argv[1],"rb");
    CHECK(f!=NULL,"authored Desktop DB seed opens");
    if(!f) return TEST_SUMMARY("test-frame-desktop");
    size_t n=fread(bytes,1,sizeof bytes,f); fclose(f);
    CHECK(n==56 && !memcmp(bytes,expected,56),"seed is literal root-view and size records at frame coordinates");
    scene_init(&s,MOCK_DIRS,2);
    CHECK(finder_shell_load_views(&s.sh,bytes,(uint32_t)n)==1,"ordinary view loader accepts frame seed");
    CHECK(s.sh.window_cap>0 && s.sh.window_cap<=FINDER_WIN_MAX,"scene has allocated Finder window slots to inspect");
    for(unsigned k=0;k<s.sh.window_cap;k++)
        CHECK(!s.sh.windows[k].open,"loading frame preference leaves every allocated window slot closed");
    CHECK(finder_win_open(&s.sh,0,0,"",1,&slot,NULL)==FINDER_WIN_OK,"ordinary volume Open succeeds");
    rgn_rect_t frame=WindowFrameRect(&s.sh.windows[slot].rec);
    CHECK(frame.left==46 && frame.top==115,"Drive A opens at independently transcribed still origin");
    CHECK(frame.right==378 && frame.bottom==239,"Drive A opens at the still's size, 332 x 124");
    MoveWindow(&s.wm,&s.sh.windows[slot].rec,81,137);
    CHECK(finder_win_close(&s.sh,slot)==FINDER_WIN_OK,"ordinary Close saves changed position");
    n=finder_desk_db_encode_all(&s.sh.desk,s.sh.views,s.sh.n_views,saved,sizeof saved);
    CHECK(n>0,"normal database encoding includes changed window preference");
    scene_init(&s,MOCK_DIRS,2);
    CHECK(finder_shell_load_views(&s.sh,saved,(uint32_t)n)==1,"next session loads saved preference");
    CHECK(finder_win_open(&s.sh,0,0,"",1,&slot,NULL)==FINDER_WIN_OK,"next session opens root normally");
    frame=WindowFrameRect(&s.sh.windows[slot].rec);
    CHECK(frame.left==81 && frame.top==137,"user arrangement supersedes shipped frame preference");
    CHECK(frame.right-frame.left==332 && frame.bottom-frame.top==124,"the saved preference keeps the frame size");
    SizeWindow(&s.wm,&s.sh.windows[slot].rec,FINDER_WIN_DEFAULT_W,FINDER_WIN_DEFAULT_H);
    CHECK(finder_win_close(&s.sh,slot)==FINDER_WIN_OK,"ordinary Close saves the default size");
    n=finder_desk_db_encode_all(&s.sh.desk,s.sh.views,s.sh.n_views,saved,sizeof saved);
    CHECK(n==32 && saved[0+8]==4,"a default-size window writes the version-one view record alone");
    scene_init(&s,MOCK_DIRS,2);
    CHECK(finder_shell_load_views(&s.sh,saved,(uint32_t)n)==1,"third session loads it");
    CHECK(finder_win_open(&s.sh,0,0,"",1,&slot,NULL)==FINDER_WIN_OK,"third session opens root");
    frame=WindowFrameRect(&s.sh.windows[slot].rec);
    CHECK(frame.right-frame.left==FINDER_WIN_DEFAULT_W && frame.bottom-frame.top==FINDER_WIN_DEFAULT_H,
          "no size record opens the documented default size");
    CHECK(!strcmp(s.sh.windows[slot].rec.titleHandle,"Drive A Files"),"frame data volume keeps its captured title");
    CHECK(finder_win_close(&s.sh,slot)==FINDER_WIN_OK,"close before switching startup-volume session");
    s.sh.volume_drive=2;
    CHECK(finder_win_open(&s.sh,0,0,"",1,&slot,NULL)==FINDER_WIN_OK,"C startup volume opens normally");
    CHECK(!strcmp(s.sh.windows[slot].rec.titleHandle,"Drive C Files"),"root title identifies C instead of claiming frame A");
    return TEST_SUMMARY("test-frame-desktop");
}
