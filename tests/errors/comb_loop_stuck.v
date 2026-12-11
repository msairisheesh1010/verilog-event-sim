// expect-error: stuck in a loop
module tb;
  reg [3:0] i;
  initial for (i = 0; i < 20; i = i + 1) ;
endmodule
