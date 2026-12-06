program CloseDemo;
var
  F: file;
  S: string;
  N: integer;
begin
  Assign(F, 'COVER.TXT');
  Rewrite(F);
  S := 'TPS';
  BlockWrite(F, S[1], 3, N);
  Close(F);
  Reset(F);
  S := '---';
  BlockRead(F, S[1], 3, N);
  Close(F);
  Writeln(N, ' bytes read back: ', S)
end.
