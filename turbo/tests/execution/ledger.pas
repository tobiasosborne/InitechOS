program ledger;
type item = record quantity, price: integer end;
var rows: array[1..3] of item;
    i, total: integer;
procedure Add(var sum: integer; count, cost: integer);
begin sum := sum + count * cost end;
begin
  for i := 1 to 3 do begin rows[i].quantity := i; rows[i].price := 7-i end;
  total := 0;
  for i := 1 to 3 do Add(total, rows[i].quantity, rows[i].price);
  writeln('invoice=', total)
end.
