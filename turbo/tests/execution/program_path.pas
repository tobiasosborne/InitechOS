{$MODE DELPHI}{$B+}{$H-}
{ TP 5.5 / DOS 3.30 MINT07, 00_arguments: ParamStr(0) reports the loaded
  executable's drive, directory and name. }
program ProgramPath;
begin
  Writeln('PROGRAM=', ParamStr(0));
  Writeln('COUNT=', ParamCount())
end.
