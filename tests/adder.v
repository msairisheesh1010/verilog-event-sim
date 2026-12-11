// Ripple-carry adder built from full-adder instances, checked exhaustively.
module full_adder(input a, input b, input cin, output s, output cout);
  assign s = a ^ b ^ cin;
  assign cout = (a & b) | (cin & (a ^ b));
endmodule

module ripple4(input [3:0] a, input [3:0] b, input cin, output [3:0] sum, output cout);
  wire c1, c2, c3;
  full_adder fa0(a[0], b[0], cin, sum[0], c1);
  full_adder fa1(a[1], b[1], c1,  sum[1], c2);
  full_adder fa2(a[2], b[2], c2,  sum[2], c3);
  full_adder fa3(.a(a[3]), .b(b[3]), .cin(c3), .s(sum[3]), .cout(cout));
endmodule

module tb;
  reg [3:0] a, b;
  reg cin;
  wire [3:0] sum;
  wire cout;
  integer i, j, k, errors;
  ripple4 dut(.a(a), .b(b), .cin(cin), .sum(sum), .cout(cout));

  initial begin
    errors = 0;
    for (i = 0; i < 16; i = i + 1)
      for (j = 0; j < 16; j = j + 1)
        for (k = 0; k < 2; k = k + 1) begin
          a = i; b = j; cin = k;
          #1;
          if ({cout, sum} != i + j + k) begin
            errors = errors + 1;
            $display("mismatch: %0d + %0d + %0d = %0d", i, j, k, {cout, sum});
          end
        end
    $display("checked 512 cases, %0d errors", errors);
    if (errors == 0) $display("PASS adder");
    else $display("FAIL adder");
  end
endmodule
