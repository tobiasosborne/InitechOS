/* initech-nylrt: serial acknowledges the actual selected name, including a
 * loaded-host prefix reset. Literal transport contract requested by factory;
 * selection itself follows existing Event Manager type-ahead semantics. */
#define main windows_main
#include "test_finder_windows.c"
#undef main
static unsigned messages;
static char last[128];
static void selected(void *user,const char *line)
{ (void)user;messages++;snprintf(last,sizeof last,"%s",line); }
static void key(FlairApp *app,unsigned ch,unsigned tick,unsigned modifiers)
{
 EventRecord ev={0};ev.what=keyDown;ev.message=ch;ev.when=tick;ev.modifiers=modifiers;
 finder_shell_procs.event(app,&ev);
}

/* Audit L003. Lay out a normal two-column window, then narrow and shorten
 * it. The active cell and the scroll thumbs must describe the same view. */
static void reveal(void)
{
 static const mock_entry_t entries[] = {
  {"ALPHA",0x10,0,2}, {"BETA",0x10,0,3}, {"CHARLIE",0x10,0,4},
  {"DELTA",0x10,0,5}, {"ECHO",0x10,0,6}, {"ZULU",0x10,0,7}
 };
 static const mock_dir_t dirs[] = {{0,entries,6}};
 static scene_t s;
 FlairApp app = {0};
 int slot = -1;
 scene_init(&s,dirs,1);
 CHECK(finder_win_open(&s.sh,0,0,"",1,&slot,NULL)==0,"open keyboard reveal fixture");
 if (slot < 0) return;
 app.userData=&s.sh;
 finder_window_t *w=&s.sh.windows[slot];
 /* The two-column grid puts ECHO, CHARLIE and ALPHA in one column. */
 key(&app,'E',1,0);
 key(&app,0x4800,2,FLAIR_EVT_MOD_SHIFT_KEY);
 CHECK(w->view.icons[2].selected && w->view.icons[4].selected &&
       finder_desk_selection_count(&w->view)==2, "first Shift-Up extends to CHARLIE");
 key(&app,0x4800,3,FLAIR_EVT_MOD_SHIFT_KEY);
 CHECK(w->view.icons[0].selected && w->view.icons[2].selected &&
       w->view.icons[4].selected && finder_desk_selection_count(&w->view)==3,
       "second Shift-Up extends from CHARLIE to ALPHA");
 SizeWindow(&s.wm,&w->rec,100,110);
 key(&app,'A',110,0);
 WindowMgr_validate(&w->rec);
 key(&app,0x4d00,111,0);
 rgn_rect_t viewport=region_get_bbox(w->rec.contRgn);
 rgn_rect_t cell=finder_desk_cell_rect(&w->view,1);
 int right_scroll=w->scroll.axis[WSCROLL_H].value;
 CHECK(w->view.icons[1].selected && right_scroll>0 && w->applied_sx==right_scroll &&
       cell.left>=viewport.left && cell.right<=viewport.right,
       "Right reveals the selected second column and updates its scrollbar");
 rgn_rect_t bar = wscroll_bar_rect(WindowFrameRect(&w->rec),WSCROLL_H);
 CHECK(region_contains_point(w->rec.updateRgn,bar.left+1,bar.top+1),
       "keyboard scroll damages the horizontal scrollbar as well as the icons");
 key(&app,0x4b00,112,0);
 cell=finder_desk_cell_rect(&w->view,0);
 CHECK(w->view.icons[0].selected && w->applied_sx<right_scroll &&
       cell.left>=viewport.left && cell.right<=viewport.right,
       "Left reveals the first column again");
 key(&app,'Z',113,0);
 cell=finder_desk_cell_rect(&w->view,5);
 CHECK(w->view.icons[5].selected && w->applied_sy>0 && w->applied_sx>0 &&
       cell.top>=viewport.top && cell.bottom<=viewport.bottom &&
       cell.left>=viewport.left && cell.right<=viewport.right,
       "type-ahead reveals the selected cell in both axes");
}

int main(void)
{
 static scene_t s;FinderCtx ctx={0};FlairApp app={0};int slot=-1;
 scene_init(&s,MOCK_DIRS,2);ctx.trace=selected;finder_shell_bind_ctx(&s.sh,&ctx);
 CHECK(finder_win_open(&s.sh,0,0,"",1,&slot,NULL)==0,"selection root opens");
 app.userData=&s.sh;s.sh.app=&app;
 key(&app,'R',100,0);
 CHECK(messages==1&&!strcmp(last,"FINDER-WIN-SELECT win=0 name=README.TXT count=1"),"selection marker names real prefix result");
 key(&app,'E',101,0);
 CHECK(messages==2&&!strcmp(last,"FINDER-WIN-SELECT win=0 name=README.TXT count=1"),"unchanged selected result still acknowledges delivered prefix");
 key(&app,'Z',102,0);CHECK(messages==2,"unmatched prefix has no false acknowledgement");
 key(&app,'R',300,0);CHECK(messages==3,"expired prefix acknowledges new real selection");
 key(&app,'R',301,FLAIR_EVT_MOD_CONTROL_KEY);CHECK(messages==3,"command chord is not a type-ahead selection");
 reveal();
 return TEST_SUMMARY("test-finder-selection");
}
