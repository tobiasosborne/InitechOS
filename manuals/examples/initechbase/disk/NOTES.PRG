* NOTES.PRG -- The remarks of the staff roster
* Initech Systems Corporation.  Sample program for Programming with
* InitechBase, Chapter 19.  Database: STAFF.DBF in USE.  Prints the
* remark of every employee of the Software department.  NOTES is a
* memo field.
GO TOP
DO WHILE .NOT. EOF()
  IF DEPT = 'SOFT'
    ? TRIM(LASTNAME) + ':'
    ? NOTES
  ENDIF
  SKIP
ENDDO
RETURN
