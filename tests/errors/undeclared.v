// expect-error: undeclared identifier 'b'
module tb;
  reg a;
  initial a = b;
endmodule
