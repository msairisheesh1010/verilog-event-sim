// expect-error: module 'child' has no port 'z'
module child(input a);
endmodule
module tb;
  reg x;
  child c(.z(x));
endmodule
