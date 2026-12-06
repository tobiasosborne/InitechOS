program EraseDemo;
var
  F: file;
  Code: integer;
begin
  Assign(F, 'SCRATCH.TXT');
  Rewrite(F);
  Close(F);
  Erase(F);
  {$I-}
  Reset(F);
  {$I+}
  Code := IOResult();
  Writeln('Reset after Erase: error ', Code)
end.
