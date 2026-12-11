// Parameter overrides (named and positional) and localparams across a hierarchy.
module shifter #(parameter WIDTH = 8, parameter AMOUNT = 1) (input [WIDTH-1:0] d, output [WIDTH-1:0] q);
  localparam TOP = WIDTH - 1;
  assign q = {d[TOP-AMOUNT:0], {AMOUNT{1'b0}}};
endmodule

module tb;
  reg  [7:0]  a = 8'b0000_0111;
  reg  [15:0] b = 16'h00F0;
  wire [7:0]  qa;
  wire [15:0] qb;
  shifter #(.AMOUNT(3)) s8(.d(a), .q(qa));
  shifter #(16, 4) s16(b, qb);

  initial begin
    #1;
    $display("qa=%b qb=%h", qa, qb);
    if (qa == 8'b0011_1000 && qb == 16'h0F00) $display("PASS params");
    else $display("FAIL params");
  end
endmodule
