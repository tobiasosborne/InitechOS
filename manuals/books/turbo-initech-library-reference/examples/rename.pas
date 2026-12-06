program RenameDemo;
var
  F, G: file;
  S: string;
  N: integer;
begin
  Assign(F, 'DRAFT.TXT');
  Rewrite(F);
  S := 'Q3';
  BlockWrite(F, S[1], 2, N);
  Close(F);
  Rename(F, 'FINAL.TXT');
  Assign(G, 'FINAL.TXT');
  Reset(G);
  S := '--';
  BlockRead(G, S[1], 2, N);
  Close(G);
  Erase(G);
  Writeln('FINAL.TXT holds ', S)
end.
