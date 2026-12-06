program Params;
var
  I: integer;
begin
  Writeln(ParamCount(), ' parameters');
  for I := 1 to ParamCount() do
    Writeln(I, ': ', ParamStr(I))
end.
