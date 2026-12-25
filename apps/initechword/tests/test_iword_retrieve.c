/* Real WP5.1 recovery: conformance/captures/W06{,-save,-reopen}.
 * The captured edited body is Readable [Bold on] Z, not discarded formatting.
 * Source bytes and saved semantics are independently checked by run.sh. */
#define main previous_face_main
#include "test_iword_face.c"
#undef main

static uint8_t input_bytes[80000];
static uint32_t input_n;
static uint32_t read_input(const char *name)
{
    FILE *f=fopen(name,"rb");
    if(!f){perror(name);exit(2);}
    uint32_t n=(uint32_t)fread(input_bytes,1,sizeof input_bytes,f);
    if(ferror(f)||!feof(f)||fclose(f)){fprintf(stderr,"fixture read failed\n");exit(2);}
    return n;
}
static void seed_input(void)
{
    tbx_host_reset();m_dir=0;
    g_mode=M_EDIT;g_current[0]=0;g_home=g_exiting=g_reveal=0;
    CHECK(tbx_app_main()==0,"retrieve","launch fresh tenant");
    CHECK(tbx_host_put_file("CASE.WP5",input_bytes,input_n),"retrieve","seed pinned input");
    m_read_limit=2;
}
static void source_unchanged(void)
{
    const tbx_host_file_t *f=tbx_host_file("CASE.WP5");
    CHECK(f&&f->size==input_n&&!memcmp(f->data,input_bytes,input_n),
          "retrieve","Retrieve and Save As preserve original source bytes");
}
static void retrieve_case(void)
{ fkey(F10,SHIFT);tks("CASE.WP5\r"); }
static void write_result(const char *dir,const char *name)
{
    const tbx_host_file_t *f=tbx_host_file(name);
    CHECK(f!=0,"retrieve","saved result exists");
    if(!f)return;
    char path[1024];snprintf(path,sizeof path,"%s/%s",dir,name);
    FILE *out=fopen(path,"wb");
    if(!out||fwrite(f->data,1,f->size,out)!=f->size||fclose(out))exit(2);
}
static void recovered(const char *dir)
{
    static const uint8_t want[]={'R','e','a','d','a','b','l','e',0xc3,12,0xc3};
    seed_input();retrieve_case();
    CHECK(g_mode==M_EDIT&&!strcmp(g_current,"A:\\CASE.WP5"),"recovery","incomplete Bold retrieves as named document");
    uint8_t body[32];
    CHECK(g_ed.doc.len==sizeof want&&iw_doc_read(&g_ed.doc,0,body,sizeof body)==sizeof want&&
          !memcmp(body,want,sizeof want),"recovery","readable text plus repaired Bold-on from real WP capture");
    source_unchanged();
    if(g_mode!=M_EDIT)return;
    g_ed.cur=g_ed.doc.len;tk('Z');
    CHECK(g_ed.dirty,"recovery","append is editable");
    fkey(F10,0);tks("RECOVER.WP5\r");
    CHECK(g_mode==M_EDIT&&!g_ed.dirty,"recovery","recovered document saves");
    source_unchanged();write_result(dir,"RECOVER.WP5");
    /* Relaunch against the saved bytes, rather than leaving the live model. */
    const tbx_host_file_t *saved=tbx_host_file("RECOVER.WP5");
    if(!saved)return;
    uint8_t copy[1024];uint32_t n=saved->size;
    CHECK(n<=sizeof copy,"recovery","saved fixture fits");
    if(n>sizeof copy)return;
    memcpy(copy,saved->data,n);
    seed_input();CHECK(tbx_host_put_file("REOPEN.WP5",copy,n),"recovery","seed saved stream");
    fkey(F10,SHIFT);tks("REOPEN.WP5\r");
    CHECK(g_mode==M_EDIT&&g_ed.doc.len==sizeof want+1&&
          iw_doc_read(&g_ed.doc,0,body,sizeof body)==sizeof want+1&&
          !memcmp(body,want,sizeof want)&&body[sizeof want]=='Z',
          "recovery","fresh tenant reopens complete recovered text and formatting");
}
static void refused(void)
{
    seed_input();tks("Keep me");retrieve_case();
    CHECK(g_mode==M_ERROR&&g_err&&!strcmp(g_err,"ERROR: Incompatible File Format"),
          "recovery","wrong complete mirror still refused");
    uint8_t body[8];
    CHECK(g_ed.doc.len==7&&iw_doc_read(&g_ed.doc,0,body,sizeof body)==7&&!memcmp(body,"Keep me",7),
          "recovery","unsupported corruption keeps existing document");
    source_unchanged();
}
/* W11-save/reopen: all 65210 source x characters survive an appended Z.
 * Check the whole body with literal byte spans, without the product reader. */
static int all_x(uint32_t n)
{
    uint8_t body[80000];
    if(g_ed.doc.len!=n||iw_doc_read(&g_ed.doc,0,body,n)!=n)return 0;
    for(uint32_t i=0;i<n;i++)if(body[i]!='x')return 0;
    return 1;
}
static void large_document(const char *dir)
{
    seed_input();m_read_limit=97;retrieve_case();
    CHECK(g_mode==M_EDIT&&!strcmp(g_current,"A:\\CASE.WP5"),"large","65537-byte captured input retrieves");
    CHECK(all_x(65210),"large","every captured source character is present");
    source_unchanged();
    if(g_mode!=M_EDIT)return;
    g_ed.cur=g_ed.doc.len;tk('Z');
    CHECK(g_mode==M_EDIT&&g_ed.dirty,"large","append beyond the old file ceiling works");
    fkey(F10,0);tks("LARGE.WP5\r");
    CHECK(g_mode==M_EDIT&&!g_ed.dirty,"large","larger document saves");
    source_unchanged();write_result(dir,"LARGE.WP5");
    const tbx_host_file_t *saved=tbx_host_file("LARGE.WP5");
    if(!saved)return;
    uint8_t copy[80000];uint32_t n=saved->size;
    CHECK(n<=sizeof copy,"large","saved stream fits test buffer");
    if(n>sizeof copy)return;
    memcpy(copy,saved->data,n);seed_input();
    CHECK(tbx_host_put_file("REOPEN.WP5",copy,n),"large","seed saved larger stream");
    fkey(F10,SHIFT);tks("REOPEN.WP5\r");
    uint8_t body[65211];
    int same=g_mode==M_EDIT&&g_ed.doc.len==sizeof body&&
        iw_doc_read(&g_ed.doc,0,body,sizeof body)==sizeof body&&body[65210]=='Z';
    for(uint32_t i=0;same&&i<65210;i++)if(body[i]!='x')same=0;
    CHECK(same,"large","fresh tenant reopens every original character and final Z");
}
static void capacity_boundary(const char *dir)
{
    /* Authored 68 KiB limit fits the unchanged 512 KiB tenant BSS contract.
     * Synthetic valid WP text derives only its opaque prefix from W11. */
    memset(input_bytes+327,'x',69633-327);input_n=69632;
    seed_input();m_read_limit=97;retrieve_case();
    CHECK(g_mode==M_EDIT&&all_x(69305),"capacity","whole 69632-byte file opens at limit");
    if(g_mode==M_EDIT){
        g_ed.cur=g_ed.doc.len;tk('Z');
        CHECK(g_mode==M_ERROR&&g_err&&!strcmp(g_err,"ERROR: Document too large")&&all_x(69305),
              "capacity","excess edit refuses visibly without losing existing bytes");
        fkey(F1,0);fkey(F10,0);tks("FULL.WP5\r");
        CHECK(g_mode==M_EDIT&&!g_ed.dirty,"capacity","full document still saves after refused edit");
        source_unchanged();write_result(dir,"FULL.WP5");
    }
    input_n=69633;seed_input();tks("Keep me");retrieve_case();
    uint8_t body[8];
    CHECK(g_mode==M_ERROR&&g_err&&!strcmp(g_err,"ERROR: Document too large"),
          "capacity","one byte beyond limit refuses visibly");
    CHECK(g_ed.doc.len==7&&iw_doc_read(&g_ed.doc,0,body,sizeof body)==7&&!memcmp(body,"Keep me",7),
          "capacity","oversized Retrieve preserves working text");
    source_unchanged();
}
/* initech-6a1n4. Real WP 5.1 retrieves a DOS text file onto a clear screen
 * and saves it as a document whose body is: CR LF and a lone LF -> [HRt]
 * (0A), a lone CR -> a space, a final Ctrl-Z dropped (captures DOSTEXT,
 * NOTES, ZEND, LFONLY saved as T1, T2, T4, T5.WP5; ~/w/s2-apps-ev/wp,
 * steps SAVE and MORE, on the legacy audit-word rig). Literal bytes. */
static const struct { const char *name, *in; uint32_t n; const char *body; } dos_cases[]={
    {"DOSTEXT.TXT","InitechDOS ANSI console support\r\nThis file selects the resident ANSI console interpreter.\r\n",91,
     "InitechDOS ANSI console support\nThis file selects the resident ANSI console interpreter.\n"},
    {"NOTES.TXT"," is the total. Call Peter.\rSaving tables to disk...\r",52,
     " is the total. Call Peter. Saving tables to disk... "},
    {"ZEND.TXT","abc\r\n\032",6,"abc\n"},
    {"LFONLY.TXT","one\ntwo\n",8,"one\ntwo\n"},
};
static void dos_text(void)
{
    for(unsigned i=0;i<sizeof dos_cases/sizeof dos_cases[0];i++){
        const char *want=dos_cases[i].body;uint32_t wn=(uint32_t)strlen(want);
        char shown[64];uint8_t body[128];
        tbx_host_reset();m_dir=0;
        g_mode=M_EDIT;g_current[0]=0;g_home=g_exiting=g_reveal=0;
        CHECK(tbx_app_main()==0,"text","launch fresh tenant");
        CHECK(tbx_host_put_file(dos_cases[i].name,dos_cases[i].in,dos_cases[i].n),"text","seed DOS text");
        fkey(F10,SHIFT);tks(dos_cases[i].name);tk('\r');
        snprintf(shown,sizeof shown,"A:\\%s",dos_cases[i].name);
        CHECK(g_mode==M_EDIT&&!strcmp(g_current,shown)&&!g_ed.dirty,dos_cases[i].name,"retrieves as the named document");
        CHECK(g_ed.doc.len==wn&&iw_doc_read(&g_ed.doc,0,body,sizeof body)==wn&&!memcmp(body,want,wn),
              dos_cases[i].name,"the body real WP 5.1 saved");
        fkey(F10,0);tks("OUT.WP5\r");
        const tbx_host_file_t *f=tbx_host_file("OUT.WP5");
        /* an independent reading of the saved file: the document area starts
         * at the little-endian offset in bytes 4..7 (real WP wrote 327 for
         * T1, T4) */
        uint32_t off=f&&f->size>=8?(uint32_t)f->data[4]|(uint32_t)f->data[5]<<8|(uint32_t)f->data[6]<<16|(uint32_t)f->data[7]<<24:0;
        CHECK(f&&f->size>=8&&!memcmp(f->data,"\xff" "WPC",4)&&off==327&&f->size==off+wn&&!memcmp(f->data+off,want,wn),
              dos_cases[i].name,"saves as a WordPerfect document with that body");
    }
    /* A Tab becomes a tab code (capture MIXED, T3.WP5: a, C1 .. C1, b,
     * [HRt][HRt], last line no end). Real WP 5.1 marks an imported tab with sub-code 00. */
    {
        static const char in[]="a\tb\r\n\r\nlast line no end";
        uint8_t body[64];
        tbx_host_reset();m_dir=0;g_mode=M_EDIT;g_current[0]=0;g_home=g_exiting=g_reveal=0;
        CHECK(tbx_app_main()==0,"text","launch fresh tenant");
        CHECK(tbx_host_put_file("MIXED.TXT",in,sizeof in-1),"text","seed DOS text");
        fkey(F10,SHIFT);tks("MIXED.TXT\r");
        uint32_t n=iw_doc_read(&g_ed.doc,0,body,sizeof body);
        CHECK(g_mode==M_EDIT&&n==1+9+1+2+16&&body[0]=='a'&&body[1]==0xC1&&body[2]==0x00&&body[9]==0xC1&&
              !memcmp(body+10,"b\n\nlast line no end",19),"text","a Tab is retrieved as a tab code");
    }
    /* Into a document: the text is inserted at the cursor (Retrieve p. 553). */
    {
        static const char in[]="x\r\ny";
        uint8_t body[16];
        tbx_host_reset();m_dir=0;g_mode=M_EDIT;g_current[0]=0;g_home=g_exiting=g_reveal=0;
        CHECK(tbx_app_main()==0,"text","launch fresh tenant");
        CHECK(tbx_host_put_file("IN.TXT",in,sizeof in-1),"text","seed DOS text");
        tks("AB");g_ed.cur=1;
        fkey(F10,SHIFT);tks("IN.TXT\r");
        uint32_t n=iw_doc_read(&g_ed.doc,0,body,sizeof body);
        CHECK(g_mode==M_EDIT&&n==5&&!memcmp(body,"Ax\nyB",5)&&g_ed.dirty&&g_current[0]==0,
              "text","retrieved into the document at the cursor, which keeps its own name");
    }
}
static void mapped_text(const char *dir, const char *input, const char *output)
{
    char path[4096];
    snprintf(path, sizeof path, "tests/fixtures/dos-text/%s", input);
    input_n = read_input(path);
    seed_input();
    retrieve_case();
    CHECK(g_mode == M_EDIT && g_ed.doc.len != 0, input, "DOS text is editable after Retrieve");
    source_unchanged();
    if (g_mode != M_EDIT) return;
    if (!strcmp(input, "HIGH.TXT")) {
        CHECK((uint8_t)m_scr[0][3] == 0x80 && m_scr[0][4] == '!',
              input, "the extended glyph occupies one screen column");
    }
    fkey(F10, 0); tks(output); tk('\r');
    CHECK(g_mode == M_EDIT && !g_ed.dirty, input, "converted document saves");
    source_unchanged();
    write_result(dir, output);
    snprintf(path, sizeof path, "%s/%s", dir, output);
    input_n = read_input(path);
    seed_input();
    retrieve_case();
    CHECK(g_mode == M_EDIT && g_ed.doc.len != 0, input, "saved document reopens");
}
static void expanded_pages(void)
{
    /* The real CODES.WP5 contains a 32-byte group and hard-page byte for
     * each input form feed. A file that cannot fit after conversion must
     * be refused without replacing the open document. */
    input_n = BANK / 33u + 1u;
    memset(input_bytes, '\f', input_n);
    seed_input();
    tks("Keep me");
    retrieve_case();
    uint8_t body[7];
    CHECK(g_mode == M_ERROR && g_err && !strcmp(g_err, "ERROR: Document too large") &&
          g_ed.doc.len == sizeof body && iw_doc_read(&g_ed.doc, 0, body, sizeof body) == sizeof body &&
          !memcmp(body, "Keep me", sizeof body), "pages", "expanded page groups fit before adoption");
    source_unchanged();
}
int main(int argc,char **argv)
{
    if(argc!=5)return 2;
    int counts[2]={0,0};g_ctr=counts;
    input_n=read_input(argv[2]);recovered(argv[1]);
    input_n=read_input(argv[3]);refused();
    input_n=read_input(argv[4]);large_document(argv[1]);capacity_boundary(argv[1]);
    dos_text();
    mapped_text(argv[1], "HIGH.TXT", "HIGH.WP5");
    mapped_text(argv[1], "CTRL.TXT", "CTRL.WP5");
    mapped_text(argv[1], "CODES.TXT", "CODES.WP5");
    expanded_pages();
    printf("test_iword_retrieve: %d checks, %d failures\n",counts[0],counts[1]);
    return counts[1]?1:0;
}
