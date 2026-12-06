program ListBatch;
var
  Entry: string;
  Found: integer;
begin
  Found := FindFile('*.BAT', Entry);
  while Found >= 0 do
  begin
    Writeln(Entry);
    Found := FindFile('', Entry)
  end;
  Writeln('end of list: ', Found)
end.
