program Launch;
var
  Status: integer;
begin
  Status := Execute('MISSING.EXE');
  Writeln('Execute returned ', Status)
end.
