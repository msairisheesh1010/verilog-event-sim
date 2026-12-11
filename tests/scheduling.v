// Event ordering inside one time step: active, #0 (inactive) and NBA regions,
// plus combinational always @* blocks reacting to their inputs.
module tb;
  reg [7:0] r = 0;
  reg [7:0] seen_active, seen_inactive, seen_nba;
  reg [3:0] sel = 0;
  reg [7:0] mux;

  always @* begin
    case (sel)
      4'd0: mux = 8'h11;
      4'd1: mux = 8'h22;
      default: mux = 8'hFF;
    endcase
  end

  initial begin
    r <= 8'd5;              // lands in the NBA region
    seen_active = r;        // still 0
    #0 seen_inactive = r;   // still 0: #0 runs before NBA updates
    #1 seen_nba = r;        // 5
    $display("active=%0d inactive=%0d after=%0d", seen_active, seen_inactive, seen_nba);

    sel = 1; #1 $display("mux(1)=%h", mux);
    sel = 9; #1 $display("mux(9)=%h", mux);

    if (seen_active == 0 && seen_inactive == 0 && seen_nba == 5 && mux == 8'hFF) $display("PASS scheduling");
    else $display("FAIL scheduling");
  end
endmodule
