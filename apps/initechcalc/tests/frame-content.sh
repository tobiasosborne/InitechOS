#!/bin/sh
# The frame's content, graded against goldens/frame (README.md "Checks").
# Expected values come only from transcription.tsv and geometry.tsv, the hand
# reading of the still; the operator's note literal is quoted from the ruling.
# Three things are graded with the same rules:
#   1. the shipped ledger document, read here with awk (no product code);
#   2. what the real tenant drew, as tests/test_calc_frame.c reports it;
#   3. TABLES.TXT saved through the tenant's ordinary Save request.
set -eu
export LC_ALL=C
bin=$1
tsv=${FRAME_TSV:?set FRAME_TSV to goldens/frame/transcription.tsv}
geom=$(dirname "$tsv")/geometry.tsv
doc=${FRAME_DOC:-data/LEDGER.TXT}
# Operator ruling 2026-11-14, gap treatment A.
note='Blank entries were not recovered from the surviving material.'
# Where it goes: the operator's ruling of 2026-11-15 on goldens/frame/README.md
# question 9, "a strip at the foot of the ledger, below the total". The total
# is the row above the still's double rules (LED.R17, "under the total").
# How the total is set: the operator's ruling of 2026-12-06 on reports
# phase5/frame/DIFFERENCES.md O5, "the total right-aligned and bold"; it ends
# on the rule the still's LEDTOTAL ends on (geometry.tsv), and the double
# rule under it is drawn, not typed (O6): two black lines, the row's top rule
# and one LEDRULE's height less one below it.
total_face=bold
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM

# Expected cells: document row = fragment row + 9 (nine ruled rows above the
# fragment, transcription README question 7), label column L = 0.
awk -F'\t' 'NR>1 && $1 ~ /^LED\.R[0-9][0-9]\.C.$/ {
    c=substr($1,10,1); if(c=="L") c=0
    print substr($1,6,2)+9 "\t" c "\t" $4 "\t" $5 }' "$tsv" > "$tmp/cells"
awk -F'\t' 'NR>1 && $2=="chart" && $4 ~ /^[0-9]+%$/ { print $4 }' "$tsv" > "$tmp/labels"
awk -F'\t' '$1=="CANON.PIE116" { print $4 }' "$tsv" > "$tmp/canon"
# The chart window's title as the still shows it, when the reading is certain
# or probable (CHT.TITLE: no title). The ledger's (LEDWIN.TITLE) is
# unreadable, so it is not graded (README question 8).
awk -F'\t' '$1=="CHT.TITLE" && ($5=="certain" || $5=="probable") { print "2\t" $4 }' "$tsv" > "$tmp/titles"
awk -F'\t' '$1=="LEDWIN" || $1=="CHARTWIN" { print $11 "\t" $12 "\t" $13 "\t" $14 }' "$geom" > "$tmp/origins"
# The column whose right rule the total ends on: the transcribed cell of the
# total's row whose right edge is LEDTOTAL's, in the still's pixels.
total_x1=$(awk -F'\t' '$1=="LEDTOTAL" { print $5 }' "$geom")
total_end=$(awk -F'\t' -v x1="$total_x1" '$1 ~ /^LED\.R16\.C[0-9]$/ && $8==x1 { print substr($1,10,1) }' "$tsv")
rule_lines=$(awk -F'\t' '$1=="LEDRULE" { print "0," $14-$12-1 }' "$geom")
# The pie's place on the 640 x 480 screen: the top face's bounds (PIE) and
# the foot of its side (PIEDEPTH), as measured on the still.
pie_box=$(awk -F'\t' '$1=="PIE" { l=$11; t=$12; r=$13 } $1=="PIEDEPTH" { b=$14 } END { print l "\t" t "\t" r "\t" b }' "$geom")
FRAME_PIE=$(awk -F'\t' '$1=="PIE" { print ($11+$13)/2, ($12+$14)/2, ($13-$11)/2, ($14-$12)/2 }' "$geom")
export FRAME_PIE

# 1. The document as the product's formats display it.
read_document() {
tr -d '\r' < "$1" | awk -F'\t' -v q="'" '
function grouped(s,   i, o, n) { n=length(s); o=""; for(i=1;i<=n;i++) { o=o substr(s,i,1); if((n-i)%3==0 && i<n) o=o "," } return o }
function shown(f,   d, v, neg, s, p) {
    if(substr(f,1,1)==q) return substr(f,2)
    if(substr(f,1,1)=="\\") return "(repeat " substr(f,2) ")"
    if(f ~ /^\(G\) [0-9.]+-?$/) return substr(f,5)
    if(f !~ /^\([FC][0-9]\) [0-9.]+-?$/) return "(bad field " f ")"
    d=substr(f,3,1)+0; v=substr(f,6); neg=(substr(v,length(v))=="-"); if(neg) v=substr(v,1,length(v)-1)
    s=sprintf("%." d "f", v+0)
    if(substr(f,2,1)=="C") { p=index(s,"."); s="$" (p ? grouped(substr(s,1,p-1)) substr(s,p) : grouped(s)) }
    return neg ? s "-" : s }
NR==1 { if($0!="INITECH LEDGER") print "OTHER\tbad header" ; next }
$1=="WINDOW" { print "WINDOW\t1\t" $2 "\t" $3 "\t" $4 "\t" $5; next }
$1=="CHART"  { print "WINDOW\t2\t" $2 "\t" $3 "\t" $4 "\t" $5; next }
$1=="SERIES" { for(i=2;i<=NF;i++) print "LABEL\t" $i "%"; next }
$1=="NOTE"   { print "NOTE\t" substr($0,6); next }
$1=="ROWS"   { next }
$1 ~ /^[0-9]+$/ { for(i=2;i<=NF;i++) if($i!="") { f=$i
    if(substr(f,1,1)=="{" && (e=index(f,"}"))) { m=substr(f,2,e-2); f=substr(f,e+1); print "MARK\t" $1 "\t" i-2 "\t" m
        if(f=="" && m=="=") { print "CELL\t" $1 "\t" i-2 "\t(double rule)"; continue } }
    print "CELL\t" $1 "\t" i-2 "\t" shown(f) }; next }
{ print "OTHER\t" $0 }'
}
read_document "$doc" > "$tmp/document"

# 2. What the tenant drew.
"$bin" "$doc" "$tmp/TABLES.TXT" > "$tmp/drawn"
read_document "$tmp/TABLES.TXT" > "$tmp/saved"

grade() {   # $1 = name, $2 = observation file
    awk -F'\t' -v name="$1" -v note="$note" -v canon="$(cat "$tmp/canon")" -v pie="$pie_box" \
        -v cells="$tmp/cells" -v labels="$tmp/labels" -v origins="$tmp/origins" -v titles="$tmp/titles" \
        -v tend="$total_end" -v tface="$total_face" -v rulelines="$rule_lines" '
    BEGIN {
        while((getline l < cells) > 0) { split(l,f,"\t"); k=f[1] SUBSEP f[2]
            if((f[4]=="certain" || f[4]=="probable") && f[3]!="") want[k]=f[3]; else empty[k]=f[4]
            if(f[3]=="(double rule)" && (!rule || f[1]+0<rule)) rule=f[1]+0 }
        for(k in want) { split(k,f,SUBSEP); if(f[1]==rule-1) total=k }
        if(tend=="" || rulelines=="" || !(total in want)) { print "FAIL " name ": no total or rule in the reference package"; bad=1 }
        while((getline l < labels) > 0) { nl++; lab[nl]=l; v=l; sub(/%$/,"",v); val[nl]=v+0; sum+=v }
        while((getline l < origins) > 0) { no++; split(l,f,"\t"); ox[no]=f[1]; oy[no]=f[2]; ex[no]=f[3]; ey[no]=f[4] }
        while((getline l < titles) > 0) { split(l,f,"\t"); title[f[1]]=f[2]; titled[f[1]]=1 }
        bad+=0 }
    function fail(s) { print "FAIL " name ": " s; bad++ }
    $1=="CELL" { k=$2 SUBSEP $3; seen[k]=1
        if(!(k in want)) { fail("row " $2 " col " $3 " shows \"" $4 "\" where the still shows " ((k in empty) ? empty[k] : "nothing (row above the fragment)")); next }
        if($4!=want[k]) fail("row " $2 " col " $3 " shows \"" $4 "\", the still reads \"" want[k] "\"") }
    $1=="SET" { k=$2 SUBSEP $3
        if(k==total) { totalset=1; if($4!="right" || $5!=tend || $6!=tface) fail("the total is set " $4 " to column " $5 ", " $6 "; the ruling sets it right, to column " tend " (LEDTOTAL), " tface) }
        else if($4!="left" || $6!="plain") fail("row " $2 " col " $3 " is set " $4 ", " $6 "; the still sets it left, plain (q11)") }
    $1=="MARK" { k=$2 SUBSEP $3
        if(k==total) { totalmarked=1; if($4!="BR") fail("the total is marked {" $4 "}; the ruling sets it bold and right, {BR}") }
        else if($4!="=" || !(k in want) || want[k]!="(double rule)") fail("row " $2 " col " $3 " is marked {" $4 "}, where the still shows " ((k in want) ? want[k] : "no mark")) }
    $1=="LINES" { k=$2 SUBSEP $3
        if((k in want) && want[k]=="(double rule)") { seen[k]=1; if($4!=rulelines) fail("row " $2 " col " $3 " has black lines at " $4 "; the still'"'"'s double rule is " rulelines " (LEDRULE)") }
        else if($4 ~ /,/) fail("row " $2 " col " $3 " has black lines at " $4 " where the still shows " ((k in want) ? want[k] : "none")) }
    $1=="LABEL" { ng++; if(lab[ng]!=$2) fail("chart label " ng " is \"" $2 "\", the still reads \"" lab[ng] "\"") }
    $1=="NOTE" { notes++; if($2!=note) fail("note reads \"" $2 "\"") }
    $1=="NOTEY" { notey=$2+0; noted=1 }
    $1=="ROWY" { rowy[$2]=$3+0; if(!(lowest in rowy) || $2+0>lowest+0) lowest=$2 }
    $1=="WINDOW" { d1=$3-ox[$2]; d2=$4-oy[$2]; if(d1<-4 || d1>4 || d2<-4 || d2>4) fail("window " $2 " opens at " $3 "," $4 "; the still puts it at " ox[$2] "," oy[$2])
        # The chart window whole (CHARTWIN): its field runs to the frame, as
        # in the still. The ledger is larger than LEDWIN (README "The ledger").
        if($2==2) { d1=$5-ex[2]; d2=$6-ey[2]; if(d1<-4 || d1>4 || d2<-4 || d2>4) fail("chart window ends at " $5 "," $6 "; the still ends it at " ex[2] "," ey[2]) } }
    $1=="TITLE" { tseen[$2]=1; if(($2 in titled) && $3!=title[$2]) fail("window " $2 " is titled \"" $3 "\"; the still reads \"" title[$2] "\"") }
    $1=="RING" { ring=$2 }
    $1=="EXTENT" { extent=1; split(pie,p,"\t")   # within 4 px, as the windows are
        off=0; for(i=1;i<=4;i++) { d=$(i+1)-p[i]; if(d<-4 || d>4) off=1 }
        if(off) fail("the pie spans " $2 "," $3 " to " $4 "," $5 "; the still puts it at " p[1] "," p[2] " to " p[3] "," p[4]) }
    $1=="NOREF" || $1=="NOCHART" { fail("unexpected " $0) }
    $1=="OTHER" || $1=="ALERT" || $1=="LAUNCH" || $1=="DROPPED" { fail("unexpected " $0) }
    END {
        for(k in want) if(!(k in seen)) { split(k,f,SUBSEP); fail("row " f[1] " col " f[2] " is empty; the still reads \"" want[k] "\"") }
        if(ng!=nl) fail(ng " chart labels, the still has " nl)
        if(sum "%" != canon) fail("the still'"'"'s labels sum to " sum "%, canon " canon)
        if(notes!=1) fail(notes+0 " notes")
        if(name=="drawn" && !totalset) fail("the total was not drawn")
        if(name!="drawn" && !totalmarked) fail("the total is not marked")
        if(name=="drawn") {   # the note at the foot: below the total and every row
            if(!noted) fail("the note has no place")
            else if(!(rule-1 in rowy)) fail("no total drawn in row " rule-1)
            else {
                if(notey<rowy[rule-1]+12) fail("the note (y " notey ") is not below the total (row " rule-1 ", y " rowy[rule-1] ")")
                if(notey<rowy[lowest]+12) fail("the note (y " notey ") is not at the foot, below row " lowest " (y " rowy[lowest] ")")
            } }
        if(ring!="") {   # slices are value/sum of a turn: a face (N) at each middle,
                         # a gap (black B or a side S) at each boundary, within 4 degrees
            if(index(ring,"o")) fail("ring has colours other than the slice face, its side and black")
            a=0
            for(i=1;i<=nl;i++) { b=a+360*val[i]/sum; m=int((a+b)/2+0.5)%360
                if(substr(ring,m+1,1)!="N") fail("no slice at " m " degrees, the middle of " lab[i])
                e=int(b+0.5); hit=0; for(j=e-4;j<=e+4;j++) if(substr(ring,(j+360)%360+1,1)!="N") hit=1
                if(!hit) fail("no gap at " e " degrees, after " lab[i])
                a=b } }
        else if(name=="drawn") fail("no ring")
        if(name=="drawn" && !extent) fail("no pie on screen")
        if(name=="drawn") for(w in titled) if(!(w in tseen)) fail("window " w " was given no title")
        exit bad>0 }' "$2"
}
rc=0
grade document "$tmp/document" || rc=1
grade drawn "$tmp/drawn" || rc=1
grade saved "$tmp/saved" || rc=1
# Product sources, shipped document and actual draw records must all omit
# the retired placeholder. Construct the test token without a self-match.
forbidden='TODO_''FRAME'
for source in calc.c include/*.h include/*.json data/LEDGER.TXT; do
    if grep -F "$forbidden" "$source" >/dev/null; then
        echo "FAIL treatment A: placeholder in $source"
        rc=1
    fi
done
if grep -F "$forbidden" "$tmp/drawn" >/dev/null; then
    echo "FAIL treatment A: placeholder in screen draw records"
    rc=1
fi
cells=$(grep -c '^CELL' "$tmp/drawn" || :)
labels=$(grep -c '^LABEL' "$tmp/drawn" || :)
if [ "$rc" -eq 0 ]; then
    echo "ok frame content: shipped document, saved TABLES.TXT and drawing agree ($cells cells, $labels labels)"
fi
echo "test_calc_frame: $((cells + labels + 2)) checks, $rc failures"
exit "$rc"
