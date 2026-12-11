// 8-bit maximal-length Fibonacci LFSR (taps 8,6,5,4): period must be 255.
module lfsr(input clk, input rst, output reg [7:0] q);
  wire feedback = q[7] ^ q[5] ^ q[4] ^ q[3];
  always @(posedge clk)
    if (rst) q <= 8'h01;
    else q <= {q[6:0], feedback};
endmodule

module tb;
  reg clk = 0, rst = 1;
  wire [7:0] q;
  integer period;
  lfsr dut(clk, rst, q);

  always #1 clk = ~clk;

  initial begin
    $dumpfile("lfsr.vcd");
    $dumpvars;
    @(negedge clk) rst = 0;   // q was loaded with 8'h01 at the first rising edge
    // Sample on falling edges so the register has settled after each rising edge.
    @(negedge clk) period = 1;
    while (q != 8'h01) begin
      @(negedge clk);
      period = period + 1;
    end
    $display("period=%0d", period);
    if (period == 255) $display("PASS lfsr");
    else $display("FAIL lfsr");
    $finish;
  end
endmodule
