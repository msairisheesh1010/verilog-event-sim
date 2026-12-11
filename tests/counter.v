// 4-bit counter with synchronous reset and enable; checks wrap-around.
module counter #(parameter WIDTH = 4) (
  input  wire             clk,
  input  wire             rst,
  input  wire             en,
  output reg  [WIDTH-1:0] count
);
  always @(posedge clk) begin
    if (rst) count <= 0;
    else if (en) count <= count + 1;
  end
endmodule

module tb;
  reg clk = 0, rst = 1, en = 0;
  wire [3:0] q;
  counter dut(.clk(clk), .rst(rst), .en(en), .count(q));

  always #5 clk = ~clk;

  initial begin
    #12 rst = 0;
    en = 1;
    repeat (18) @(posedge clk);
    #1 $display("t=%0t count=%0d", $time, q);
    en = 0;
    repeat (3) @(posedge clk);
    #1 $display("t=%0t count=%0d (held)", $time, q);
    if (q == 4'd2) $display("PASS counter");
    else $display("FAIL counter: expected 2, got %0d", q);
    $finish;
  end
endmodule
