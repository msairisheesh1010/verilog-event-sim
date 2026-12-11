// Moore FSM that detects the serial pattern 1011 (overlapping).
module detector(input clk, input rst, input din, output reg found);
  localparam S0 = 3'd0, S1 = 3'd1, S10 = 3'd2, S101 = 3'd3, S1011 = 3'd4;
  reg [2:0] state, next;

  always @(posedge clk or posedge rst)
    if (rst) state <= S0;
    else state <= next;

  always @(*) begin
    case (state)
      S0:    next = din ? S1 : S0;
      S1:    next = din ? S1 : S10;
      S10:   next = din ? S101 : S0;
      S101:  next = din ? S1011 : S10;
      S1011: next = din ? S1 : S10;
      default: next = S0;
    endcase
  end

  always @(*) found = (state == S1011);
endmodule

module tb;
  reg clk = 0, rst = 1, din = 0;
  wire found;
  reg [15:0] pattern = 16'b1011_0110_1101_1000;  // shifted in MSB first
  integer i, hits;
  detector dut(clk, rst, din, found);

  always #5 clk = ~clk;

  initial begin
    hits = 0;
    #7 rst = 0;
    for (i = 15; i >= 0; i = i - 1) begin
      din = pattern[i];
      @(posedge clk);
      #1 if (found) begin
        hits = hits + 1;
        $display("found at bit %0d, t=%0t", i, $time);
      end
    end
    if (hits == 4) $display("PASS fsm");
    else $display("FAIL fsm: %0d hits", hits);
    $finish;
  end
endmodule
