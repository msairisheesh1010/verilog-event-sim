// Non-blocking assignments sample every right-hand side before any update,
// so two registers swap in one clock edge. Blocking assignments do not.
module tb;
  reg clk = 0;
  reg [7:0] a = 8'd1, b = 8'd2;   // swapped with <=
  reg [7:0] c = 8'd1, d = 8'd2;   // "swapped" with =

  always @(posedge clk) begin
    a <= b;
    b <= a;
  end
  always @(posedge clk) begin
    c = d;
    d = c;
  end

  initial begin
    #1 clk = 1;
    #1 $display("nba: a=%0d b=%0d  blocking: c=%0d d=%0d", a, b, c, d);
    if (a == 2 && b == 1 && c == 2 && d == 2) $display("PASS nba_swap");
    else $display("FAIL nba_swap");
  end
endmodule
