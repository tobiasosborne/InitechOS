dBASE III PLUS 1.1 under DOS 3.30, 6 December 2026: JOIN and UPDATE
(GOLDEN-MASTER item 5). CAP.PRG run by the capture wrapper (SET TALK OFF, DO
CAP); it builds ORD.DBF and P2.DBF from PARTS.DBF first. The *.DBF.REF tables
are genuine's after the run. JOIN pairs records in both tables' orders and
treats a non-Logical condition as false; UPDATE accumulates several source
records into one target record, and RANDOM needs the target indexed.
