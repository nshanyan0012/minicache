// BRRIP insertion: "long" (2) once every 32 fills, otherwise "distant" (3).
// One 5-bit counter for the whole cache. SRRIP always inserts 2.
module bimodal_insert (
    input  wire       clk,
    input  wire       rst,
    input  wire       fill,      // a fill happens this cycle (op 2 or 3)
    output wire [1:0] insert
);
    reg [4:0] cnt;
    assign insert = (cnt == 5'd0) ? 2'd2 : 2'd3;
    always @(posedge clk)
        if (rst) cnt <= 5'd0;
        else if (fill) cnt <= cnt + 1'b1;
endmodule
