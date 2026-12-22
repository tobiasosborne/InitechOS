/* HELP.DBS as InitechBase writes and reads it (tools/ibase_help_pack.c packs
 * help/help.txt, cmd/help.c shows it). The format is InitechBase's own; III+'s
 * file of the same name is another format and is not read.
 *
 *   0  8 bytes  IBASE_HELP_MAGIC
 *   8  u16      topics
 *  10  u16      names (each topic's screen name first, then the aliases)
 *  12  u16      bytes of the name table
 *  14  u16      zero
 *  16  topics times: u32 offset of the topic, u16 its length, u16 zero
 *      names times: u16 topic, the name in capitals, NUL
 *      the topics: kind byte, title NUL, then lines to an IBASE_HELP_END:
 *        IBASE_HELP_LINE    text NUL
 *        IBASE_HELP_OPTION  number, u16 topic, text NUL   (a menu option)
 *        IBASE_HELP_NUMBER  number, u16 topic             (a numbered name)
 * Numbers are little endian. In text, 80h+n stands for n blanks. */
#ifndef INITECH_IBASE_HELP_FORMAT_H
#define INITECH_IBASE_HELP_FORMAT_H
#define IBASE_HELP_FILE_NAME "HELP.DBS"
#define IBASE_HELP_MAGIC "IBHELP1\x1a"
#define IBASE_HELP_HEADER 16u
#define IBASE_HELP_PAGE 1536u      /* the longest topic */
#define IBASE_HELP_ROWS 14         /* text rows 8 to 21 */
enum { IBASE_HELP_END, IBASE_HELP_LINE, IBASE_HELP_OPTION, IBASE_HELP_NUMBER };
/* What row 23 offers, as III+'s five kinds of screen (forms-h01 to h07). */
enum { IBASE_HELP_MAIN, IBASE_HELP_MENU, IBASE_HELP_NAMES, IBASE_HELP_INFO, IBASE_HELP_NEXT };
#endif
