var
  P, D: string;
  F: file;
  N, I: integer;
procedure Require(Yes: boolean; Msg: string);
begin
  if not Yes then begin Writeln('FAIL ', Msg); Halt(1) end
end;
procedure Expect(Path, Expected: string);
begin
  Assign(F, Path); Reset(F, 1); Require(IOResult() = 0, 'exists: ' + Path);
  BlockRead(F, D[1], 255, N); Close(F); I := IOResult(); SetLength(D, N);
  Require(D = Expected, 'bytes: ' + Path)
end;
begin
  FileMode := 0; FileDrive := 'C'; FileDir := 'C:';
  IdeStart(); UiMode := ModeEditor; TypeChar('X');
  if ParamStr(1) = 'bare' then
  begin
    { initech-b029x. Real TP 5.5, F2 on NONAME, PAY, Enter: saved as
      PAY.PAS, the status line reads C:PAY.PAS (s2day-ev/tp55-bare,
      01_after_save.txt and 02_dir.txt). }
    SaveCommand(); NameText := 'pay'; NameAccept();
    Require(not EdModified, 'bare name saves');
    Expect('PAY.PAS', 'X' + chr(26));
    Assign(F, 'PAY'); Reset(F, 1); Require(IOResult() <> 0, 'no file PAY without extension');
    Require(FileName = 'PAY.PAS', 'status line names PAY.PAS');
    Writeln('PASS first save bare'); Halt(0)
  end;
  if ParamStr(1) = 'write' then
  begin
    { Real TP 5.5, File > Write to, QQQ, Enter: saved as QQQ.PAS, the
      status line reads C:QQQ.PAS (s2-apps-ev/tp/wt, 01_after_write.txt
      and disk/TP55.mdir). }
    OpenName(NameWrite); NameText := 'qqq'; NameAccept();
    Require(not EdModified, 'Write to a bare name saves');
    Expect('QQQ.PAS', 'X' + chr(26));
    Assign(F, 'QQQ'); Reset(F, 1); Require(IOResult() <> 0, 'no file QQQ without extension');
    Require(FileName = 'QQQ.PAS', 'status line names QQQ.PAS');
    Writeln('PASS first save write'); Halt(0)
  end;
  SaveCommand(); NameText := 'DOC.PAS';
  if ParamStr(1) = 'open' then begin FaultKind := 'open'; FaultAt := 1 end;
  NameAccept(); FaultKind := '';
  if ParamStr(1) = 'open' then
  begin
    Require(UiMode = ModeError, 'probe error is refused');
    Require(EdModified, 'probe failure stays dirty');
    Expect('DOC.PAS', 'OLD')
  end
  else
  begin
    Require(UiMode = ModeOverwrite, 'first F2 confirms overwrite before writing');
    Expect('DOC.PAS', 'OLD');
    if ParamStr(1) = 'yes' then
    begin
      IdeKey(ord('Y'));
      Require(not EdModified, 'confirmed first save succeeds');
      Expect('DOC.PAS', 'X' + chr(26)); Expect('DOC.BAK', 'OLD')
    end
    else
    begin
      if ParamStr(1) = 'no' then IdeKey(ord('N')) else IdeKey(KeyEsc);
      Require(EdModified, 'refused overwrite stays dirty');
      Expect('DOC.PAS', 'OLD')
    end
  end;
  Writeln('PASS first save ', ParamStr(1))
end.
