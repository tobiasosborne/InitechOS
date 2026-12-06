program Missing;
var
  F: file;
  Code: integer;
begin
  Assign(F, 'LEDGER.OLD');
  {$I-}
  Reset(F);
  {$I+}
  Code := IOResult();
  if Code = 0 then
    Writeln('LEDGER.OLD is open')
  else
    Writeln('LEDGER.OLD cannot be opened: error ', Code);
  Writeln('IOResult again: ', IOResult())
end.
