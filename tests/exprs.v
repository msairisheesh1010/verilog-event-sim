// Operators, selects, concatenation, replication, reductions and loops.
module tb;
  reg [7:0] x = 8'b1010_0110;
  reg [7:0] y;
  reg [15:0] w;
  reg [3:0] n;
  integer i, ones, errors;

  initial begin
    errors = 0;

    y = {x[3:0], x[7:4]};
    if (y !== 8'b0110_1010) begin errors = errors + 1; $display("nibble swap %b", y); end

    w = {2{x}};
    if (w != 16'hA6A6) begin errors = errors + 1; $display("replicate %h", w); end

    if ((&x) != 0 || (|x) != 1 || (^x) != 0) begin errors = errors + 1; $display("reductions"); end

    ones = 0;
    for (i = 0; i < 8; i = i + 1) ones = ones + x[i];
    if (ones != 4) begin errors = errors + 1; $display("popcount %0d", ones); end

    n = 0;
    while (n < 10) n = n + 3;
    if (n != 12) begin errors = errors + 1; $display("while %0d", n); end

    y = x;
    y[0] = 1'b1;
    y[7:6] = 2'b01;
    if (y != 8'b0110_0111) begin errors = errors + 1; $display("part assign %b", y); end

    y = (x > 8'd100) ? x >> 2 : x << 1;
    if (y != 8'd41) begin errors = errors + 1; $display("ternary/shift %0d", y); end

    y = -8'd1;
    if (y != 8'hFF) begin errors = errors + 1; $display("negate %h", y); end

    y = 8'd200 + 8'd100;  // wraps in an 8-bit destination
    if (y != 8'd44) begin errors = errors + 1; $display("wrap %0d", y); end

    $display("x=%b hex=%h dec=%d", x, x, x);
    if (errors == 0) $display("PASS exprs");
    else $display("FAIL exprs: %0d errors", errors);
  end
endmodule
