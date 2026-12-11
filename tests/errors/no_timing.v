// expect-error: always block has no timing control
module tb;
  reg a = 0;
  always a = ~a;
endmodule
