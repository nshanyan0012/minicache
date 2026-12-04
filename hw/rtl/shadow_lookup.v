// Tag lookup in one shadow set: hit and its way, or the first empty way.
module shadow_lookup #(parameter WAYS = 8, parameter W = 3, parameter T = 8) (
    input  wire [WAYS*T-1:0] tags,
    input  wire [WAYS-1:0]   valid,
    input  wire [T-1:0]      tag,
    output reg               hit,
    output reg  [W-1:0]      hit_way,
    output reg               has_free,
    output reg  [W-1:0]      free_way
);
    integer i;
    always @* begin
        hit = 1'b0; hit_way = {W{1'b0}};
        has_free = 1'b0; free_way = {W{1'b0}};
        for (i = WAYS - 1; i >= 0; i = i - 1) begin
            if (valid[i] && tags[i*T +: T] == tag) begin hit = 1'b1; hit_way = i[W-1:0]; end
            if (!valid[i]) begin has_free = 1'b1; free_way = i[W-1:0]; end
        end
    end
endmodule
