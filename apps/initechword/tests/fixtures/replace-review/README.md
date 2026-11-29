WordPerfect 5.1 03-09-92, DOS 3.30, QEMU 486. The review captures
show Ctrl-M in replacement text as [SRt] and axb becoming "a b".
For capitalization, matching "dog" and replacing with "3cat"
keeps "3cat" even when the match was DOG. Replacing "1dog" with
"cat" in "1Dog 1DOG 1dog" yields "cat cat cat".
After replacing "dog" with "cat" throughout "Dog dog DOG", the caret
follows the first character of the final replacement. X makes the
result "Cat cat CXat" (after-typing.vga).
Answer Yes for both "dog" matches. F10 then X is a filename
while the document still reads "fox fox" (confirmed-save.vga).
F10 then X also opens Save immediately after a no-match pass
(no-match-save.vga).
From the end of "dog dog", replace "dog" with "x" using
Alt-F2, N, Up, dog, Shift-F2, x, Escape. The first search skips
the match ending at the caret and leaves "x dog" (backward.vga).
The same sequence over "dogdogdog" yields "xxdog", so later
searches include adjacent earlier matches. A trailing space
makes the preceding match eligible and leaves "x x ".
