{ FPC platform adapter for the independent host bootstrap. Not shipped or
  read by Turbo Initech. CLI compilation never uses screen/EXEC services. }
unit HostRTL;
{$MODE DELPHI}{$H-}
interface
function FileAttributes(var F: file): integer;
function FindFile(Mask: string; var Entry: string): integer;
procedure ScreenPage(Op: integer; var First: char);
function Execute(var Path: string): integer;
function ReadKey(): char;
function DosMemory(): integer;
implementation
uses Dos;
var
  FindEntry: Dos.SearchRec;
  FindActive: boolean;

function FindFile(Mask: string; var Entry: string): integer;
var I: integer;
begin
  if Mask <> '' then
  begin
    if FindActive then Dos.FindClose(FindEntry);
    for I := 1 to Length(Mask) do
      if Mask[I] = chr(92) then Mask[I] := '/';
    if Copy(Mask, Length(Mask) - 2, 3) = '*.*' then SetLength(Mask, Length(Mask) - 2);
    Dos.FindFirst(Mask, Directory or Hidden, FindEntry)
  end
  else if FindActive then Dos.FindNext(FindEntry)
  else DosError := 18;
  FindActive := DosError = 0;
  if FindActive then
  begin
    Entry := FindEntry.Name;
    FindFile := FindEntry.Attr
  end
  else
  begin
    Entry := '';
    FindFile := -DosError
  end
end;

function FileAttributes(var F: file): integer;
var A: word;
begin
  GetFAttr(F, A);
  if DosError = 0 then FileAttributes := A
  else if DosError = 3 then FileAttributes := -2
  else FileAttributes := -DosError
end;
procedure ScreenPage(Op: integer; var First: char);
begin
  { The host bootstrap has no InitechDOS display. A host IDE request fails
    explicitly; target screen journeys use the actual published gate. }
  Writeln('Host bootstrap has no InitechDOS screen page.'); Halt(201)
end;
function Execute(var Path: string): integer;
begin
  Dos.Exec(Path, '');
  if DosError <> 0 then Execute := -DosError else Execute := DosExitCode
end;
function DosMemory(): integer;
begin
  DosMemory := GetHeapStatus().TotalFree
end;
function ReadKey(): char;
begin
  Writeln('Host bootstrap has no InitechDOS keyboard.'); Halt(201); ReadKey := chr(0)
end;
initialization
  FileMode := 0
end.
