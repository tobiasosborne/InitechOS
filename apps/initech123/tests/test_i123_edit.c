/* R2.2 Reference pp. 1-22/1-23 and fixtures/edit/EDITKEYS.WK1.
 * Drive actual face keys; tests/run.sh independently reads the saved LABELs. */
#define main i123_quit_oracle_main
#include "test_i123_quit.c"
#undef main

static void ek(int vk, int mods)
{
    tbx_event_t e = {0};
    e.what = keyDown; e.message = vk << 8; e.modifiers = mods;
    if (vk == 0x0f) e.message |= '\t';
    tbx_app_event(&e);
}
static void edit_cases(void)
{
    static const unsigned char keys[][5] = {
        {0x4b}, {0x4b,0x4b,0x4d}, {0x47}, {0x47,0x4f},
        {0x8f}, {0x47,0x0f}, {0xcb}, {0x47,0xcd},
        {0x4b,0x53}, {0x4b,0x0e}, {0x4b,0x4b,0x52},
        {0x47,0x52,0x52}, {0x4f,0x53}, {0x47,0x0e},
        {0x47,0x8f,0x4b}, {0x4f,0x0f,0x4d}
    };
    for (unsigned i=0; i<sizeof keys/sizeof keys[0]; ++i) {
        char addr[20];
        ek(0x3f,0); snprintf(addr,sizeof addr,"A%u",i+1); tks(addr); tk('\r');
        tks("ABCDEFGHIJ\r"); ek(0x3c,0);
        CHECK(g_epos==11 && !g_overwrite,"EDIT","F2 starts at end in insert mode");
        for (unsigned j=0; j<5 && keys[i][j]; ++j) {
            unsigned k=keys[i][j];
            ek(k==0x8f?0x0f:k==0xcb?0x4b:k==0xcd?0x4d:(int)k,
               k==0x8f?0x0200:(k==0xcb||k==0xcd)?0x1000:0);
        }
        if (i!=8 && i!=9) tk('X');
        CHECK(g_mode==M_EDIT && i123_cursor_col(&g_sheet)==0 && i123_cursor_row(&g_sheet)==i,
              "EDIT", "inline key must keep the sheet pointer and EDIT mode");
        tk('\r');
    }
    tks("/fsEDITKEYS\r");
    CHECK(file_exists("EDITKEYS.WK1"),"EDIT","save edited labels for independent readback");
}
static void edit_values(void)
{
    tks("123\r"); ek(0x3c,0); ek(0x4b,0);
    CHECK(g_epos==2,"EDIT","Left moves one character before numeric entry");
    tk('0'); tk('\r'); right();
    tks("+12+3\r"); ek(0x3c,0); ek(0x4b,0); tk('4'); tk('\r'); right();
    ek(0x3c,0); ek(0x47,0); ek(0x53,0); ek(0x0e,0); ek(0x0f,0);
    CHECK(g_epos==0 && g_elen==0,"EDIT","empty boundaries remain at zero");
    tks("Alpha\r"); right();
    tks("Old\r"); ek(0x3c,0); ek(0x4b,0); tk('X'); tk(27); tk(27);
    CHECK(g_mode==M_READY,"EDIT","Esc twice cancels the pending edit");
    right(); tks("123"); ek(0x3c,0); ek(0x47,0); ek(0x53,0); ek(0x3c,0);
    CHECK(g_mode==M_VALUE,"EDIT","F2 during typing then F2 returns to VALUE");
    tk('4'); tk('\r');
    tks("/fsNUMFORM\r");
}
/* Read the reference control panel independently of the face's edit state. */
static void captured_line(const char *capture, const char *mode)
{
    char path[128], expected[84];
    snprintf(path, sizeof path, "tests/fixtures/references/%s.txt", capture);
    FILE *f = fopen(path, "r");
    if (!f || !fgets(expected, sizeof expected, f) || !fgets(expected, sizeof expected, f))
        exit(2);
    fclose(f);
    expected[strcspn(expected, "\n")] = '\0';
    CHECK(line_has(0, mode) && !strncmp(m_scr[1], expected, strlen(expected)),
          capture, "control panel matches Lotus");
}

static void edit_references(void)
{
    static const char *const cycle[] = {"edit0", "edit1", "edit2", "edit3", "edit4"};
    tks("+B2\r"); ek(0x3c, 0);
    for (unsigned i = 0; i < sizeof cycle / sizeof cycle[0]; i++) {
        captured_line(cycle[i], "EDIT");
        ek(0x3e, 0);
    }
    tk('X'); captured_line("cursor_end", "EDIT");
    tk(27); tk(27);

    tks("+B2+C3\r"); ek(0x3c, 0); ek(0x47, 0); ek(0x3e, 0);
    captured_line("first1", "EDIT");
    ek(0x4d, 0); ek(0x3e, 0); captured_line("first2", "EDIT");
    ek(0x4d, 0); ek(0x3e, 0); captured_line("first3", "EDIT");
    ek(0x4f, 0); ek(0x3e, 0); captured_line("second1", "EDIT");
    tk(27); tk(27);

    tks("@SUM(B2..C3)\r"); ek(0x3c, 0);
    static const char *const range[] = {"range0", "range_at_end", "range1", "range2", "range3", "range4"};
    for (unsigned i = 0; i < sizeof range / sizeof range[0]; i++) {
        captured_line(range[i], "EDIT");
        if (i == 1) ek(0x4b, 0);
        ek(0x3e, 0);
    }
    tk(27); tk(27);
    tks("@SUM(B2..$C3)"); ek(0x3c, 0); ek(0x3e, 0);
    captured_line("mixed_end", "EDIT");
    ek(0x47, 0); ek(0x0f, 0); ek(0x3e, 0); tk('X');
    captured_line("range_cursor_first", "EDIT");
}

static void point_references(void)
{
    tk('+'); ek(0x3e, 0); captured_line("no_point", "VALUE");
    right(); captured_line("point0", "POINT");
    ek(0x3e, 0); captured_line("point1", "POINT");
    ek(0x50, 0); captured_line("point_move", "POINT");
    ek(0x3e, 0); captured_line("point2", "POINT");
    tk('.'); captured_line("point_anchor", "POINT");
    right(); ek(0x50, 0); captured_line("point_range0", "POINT");
    const char *const shots[] = {"point_range1", "point_range2", "point_range3", "point_range4"};
    for (unsigned i = 0; i < sizeof shots / sizeof shots[0]; i++) {
        ek(0x3e, 0);
        captured_line(shots[i], "POINT");
    }
    tk(27); captured_line("point_esc", "VALUE"); tk(27);
    CHECK(line_has(0, "READY") && line_has(0, "A1:"), "POINT", "Esc restores the entry cell");

    tk('+'); right(); ek(0x3e, 0); ek(0x0e, 0);
    captured_line("point_backspace", "POINT");
    right(); ek(0x3e, 0); tks("+4");
    captured_line("point_ended", "VALUE"); tk('\r');
    CHECK(line_has(0, "A1:") && line_has(0, "READY"), "POINT", "Enter keeps the formula at A1");
    ek(0x3f, 0); tks("A2\r");
    tks("@SUM("); right(); tk('.'); ek(0x50, 0);
    ek(0x3e, 0); ek(0x3e, 0); tks(")\r");
    tks("/fsF4KEYS\r");
}

static void long_line(void)
{
    char entry[222];
    entry[0] = '\'';
    for (int i = 1; i <= 11; i++)
        snprintf(entry + 1 + (i - 1) * 20, 21, "%02dabcdefghijklmnopqr", i);
    tks(entry); tk('\r'); ek(0x3c, 0);
    char view[SCR_W + 1];
    strcpy(view, m_scr[1]);
    CHECK(strchr(view, '_') && strstr(view, "11abcdefghijklmnopqr"), "long EDIT", "F2 shows the end and caret");
    ek(0x4b, 0); ek(0x0f, FLAIR_EVT_MOD_SHIFT_KEY);
    CHECK(!strncmp(m_scr[1], view, strlen(view) - 1), "long EDIT", "Left and Shift-Tab keep the visible span");
    ek(0x47, 0);
    CHECK(!strncmp(m_scr[1], entry, SCR_W), "long EDIT", "Home shows the beginning");
    ek(0x4d, 0); tk('X'); ek(0x4f, 0); tk('\r');
    char saved[242];
    cell(0, 0, saved, sizeof saved);
    CHECK(saved[0] == entry[0] && saved[1] == 'X' && !strcmp(saved + 2, entry + 1),
          "long EDIT", "insertion near Home keeps the complete tail");
}
int main(int argc,char **argv)
{
    if(argc!=2)return 2;
    m_dir=argv[1];
    g_ctr=mmap(0,2*sizeof(int),PROT_READ|PROT_WRITE,MAP_SHARED|MAP_ANONYMOUS,-1,0);
    if(g_ctr==MAP_FAILED)return 2;
    g_ctr[0]=g_ctr[1]=0;
    launch("EDIT keys",edit_cases);
    launch("EDIT numeric/formula/cancel",edit_values);
    launch("F4 edit references",edit_references);
    launch("F4 point references",point_references);
    launch("EDIT long line",long_line);
    printf("Initech 123 EDIT: %d checks, %d failures\n",g_ctr[0],g_ctr[1]);
    return g_ctr[1]?1:0;
}
