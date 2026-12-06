program Attributes;
var
  F: file;
begin
  Assign(F, 'NEW.TXT');
  Rewrite(F);
  Close(F);
  Writeln('NEW.TXT: ', FileAttributes(F));
  Assign(F, 'NONE.TXT');
  Writeln('NONE.TXT: ', FileAttributes(F))
end.
