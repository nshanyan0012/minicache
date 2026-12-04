// Synthesis tops: the replacement logic of ONE access port of an 8-way cache.
// Per-set state (ages, RRPVs, ...) and shadow tags are kept in RAM in a real
// cache; here they are inputs/outputs, so the numbers below count only LOGIC.
// Storage cost is counted separately (bits per set, see results/).
// The "fmax_*" wrappers keep the state of one set in registers so that the
// critical path state -> logic -> state can be timed by nextpnr.

module unit_lru(input [23:0] s, input [1:0] op, input [2:0] way, output [23:0] n, output [2:0] v);
    lru_core #(8, 3) c(s, op, way, n, v);
endmodule

module unit_plru(input [6:0] s, input [1:0] op, input [2:0] way, output [6:0] n, output [2:0] v);
    plru_core #(8, 3) c(s, op, way, n, v);
endmodule

module unit_fifo(input [2:0] s, input [1:0] op, input [2:0] way, output [2:0] n, output [2:0] v);
    fifo_core #(8, 3) c(s, op, way, n, v);
endmodule

module unit_random(input clk, input rst, input [1:0] op, output [2:0] v);
    lfsr16 #(3) r(clk, rst, op == 2'd3, v);
endmodule

module unit_srrip(input [15:0] s, input [1:0] op, input [2:0] way, output [15:0] n, output [2:0] v);
    rrip_core #(8, 3) c(s, op, way, 2'd2, n, v);
endmodule

module unit_brrip(input clk, input rst, input [15:0] s, input [1:0] op, input [2:0] way,
                  output [15:0] n, output [2:0] v);
    wire [1:0] ins;
    bimodal_insert b(clk, rst, op[1], ins);
    rrip_core #(8, 3) c(s, op, way, ins, n, v);
endmodule

// DRRIP: RRIP + bimodal counter + 10-bit PSEL; leader roles from the set index.
module unit_drrip(input clk, input rst, input [15:0] s, input [1:0] op, input [2:0] way,
                  input [4:0] set_lo, output [15:0] n, output [2:0] v);
    wire [1:0] ins_b;
    reg [9:0] psel;
    wire srrip_leader = set_lo == 5'd0, brrip_leader = set_lo == 5'd1;
    wire use_b = brrip_leader | (!srrip_leader & psel[9]);
    bimodal_insert b(clk, rst, op[1] & use_b, ins_b);
    rrip_core #(8, 3) c(s, op, way, use_b ? ins_b : 2'd2, n, v);
    always @(posedge clk)
        if (rst) psel <= 10'd512;
        else if (op[1] && srrip_leader && psel != 10'd1023) psel <= psel + 1'b1;
        else if (op[1] && brrip_leader && psel != 10'd0) psel <= psel - 1'b1;
endmodule

// Shadow selector over LRU + Random + BRRIP (the thesis' main design), 8-way,
// T-bit partial shadow tags. Real side: LRU and RRIP state of the accessed set
// are both updated; the victim comes from the selected candidate. Shadow side
// (only on sampled sets): each candidate looks up the tag in its own shadow set,
// updates its own shadow state, and reports a miss to the selector.
// DELAY = 0: the learner sees this access's shadow misses and the victim uses the
//            updated choice in the same cycle (exactly the C++ default).
// DELAY = 1: pipelined (C++ "@...d"): the shadow misses are registered and learned
//            in the next cycle; the victim uses the registered choice.
module unit_shadow3 #(parameter T = 8, parameter DELAY = 0) (
    input clk, input rst,
    // real side: op/way of this access (op 3 = miss in a full set)
    input  [23:0] s_lru, input [15:0] s_rrip, input [1:0] op, input [2:0] way,
    output [23:0] n_lru, output [15:0] n_rrip, output [2:0] victim,
    // shadow side: the sampled set of each candidate
    input sampled, input [T-1:0] tag,
    input [8*T-1:0] tags_lru, input [7:0] val_lru, input [23:0] sh_lru,
    input [8*T-1:0] tags_rnd, input [7:0] val_rnd,
    input [8*T-1:0] tags_rrp, input [7:0] val_rrp, input [15:0] sh_rrip,
    output [8*T-1:0] ntags_lru, output [7:0] nval_lru, output [23:0] nsh_lru,
    output [8*T-1:0] ntags_rnd, output [7:0] nval_rnd,
    output [8*T-1:0] ntags_rrp, output [7:0] nval_rrp, output [15:0] nsh_rrip,
    output [1:0] selected
);
    // ---- shadow side and the learner (decides `sel` for this access)
    wire [2:0] miss;
    wire [1:0] sel, sel_next;
    shadow_cand_lru  #(T) c0(sampled, tag, tags_lru, val_lru, sh_lru, ntags_lru, nval_lru, nsh_lru, miss[0]);
    shadow_cand_rnd  #(T) c1(clk, rst, sampled, tag, tags_rnd, val_rnd, ntags_rnd, nval_rnd, miss[1]);
    shadow_cand_rrip #(T) c2(clk, rst, sampled, tag, tags_rrp, val_rrp, sh_rrip, ntags_rrp, nval_rrp, nsh_rrip, miss[2]);
    reg [2:0] miss_q; reg sampled_q;
    always @(posedge clk)
        if (rst) begin miss_q <= 3'b0; sampled_q <= 1'b0; end
        else begin miss_q <= miss; sampled_q <= sampled; end
    miss_selector #(3, 2, DELAY) learner(clk, rst, DELAY ? sampled_q : sampled, DELAY ? miss_q : miss,
                                         selected, sel_next);
    assign sel = DELAY ? selected : sel_next;

    // ---- real side: victims proposed by each candidate from the current state
    wire [2:0] v_lru, v_rnd, v_rrip;
    wire [1:0] ins;
    wire [23:0] unused_lru;
    wire [15:0] aged_fill;
    lru_core  #(8, 3) lv(s_lru, 2'd0, 3'd0, unused_lru, v_lru);
    lfsr16    #(3)    lf(clk, rst, op == 2'd3 && sel == 2'd1, v_rnd);
    bimodal_insert    bi(clk, rst, op[1], ins);
    // RRIP: if it chooses the victim, its set is aged first (op 3), else it only sees a fill
    rrip_core #(8, 3) rv(s_rrip, 2'd3, 3'd0, ins, aged_fill, v_rrip);
    assign victim = sel == 2'd0 ? v_lru : sel == 2'd1 ? v_rnd : v_rrip;

    // ---- real side: every candidate tracks the access
    wire [2:0] w_real  = op == 2'd3 ? victim : way;
    wire [1:0] op_fill = op == 2'd3 ? 2'd2 : op;    // victim known: a fill of that way
    wire [15:0] plain;
    wire [2:0] unused_v1, unused_v2;
    lru_core  #(8, 3) lu(s_lru, op_fill, w_real, n_lru, unused_v1);
    rrip_core #(8, 3) ru(s_rrip, op_fill, w_real, ins, plain, unused_v2);
    assign n_rrip = (op == 2'd3 && sel == 2'd2) ? aged_fill : plain;
endmodule

// One candidate in one shadow set: lookup, choose a way, write the tag, update state.
module shadow_cand_lru #(parameter T = 8) (
    input sampled, input [T-1:0] tag, input [8*T-1:0] tags, input [7:0] val, input [23:0] st,
    output reg [8*T-1:0] ntags, output reg [7:0] nval, output [23:0] nst, output miss);
    wire hit, has_free; wire [2:0] hw, fw, vic;
    shadow_lookup #(8, 3, T) lk(tags, val, tag, hit, hw, has_free, fw);
    wire [1:0] op = !sampled ? 2'd0 : hit ? 2'd1 : has_free ? 2'd2 : 2'd3;
    lru_core #(8, 3) c(st, op, hit ? hw : fw, nst, vic);
    wire [2:0] w = op == 2'd3 ? vic : fw;
    assign miss = sampled & !hit;
    always @* begin
        ntags = tags; nval = val;
        if (miss) begin ntags[w*T +: T] = tag; nval[w] = 1'b1; end
    end
endmodule

module shadow_cand_rnd #(parameter T = 8) (
    input clk, input rst, input sampled, input [T-1:0] tag, input [8*T-1:0] tags, input [7:0] val,
    output reg [8*T-1:0] ntags, output reg [7:0] nval, output miss);
    wire hit, has_free; wire [2:0] hw, fw, vic;
    shadow_lookup #(8, 3, T) lk(tags, val, tag, hit, hw, has_free, fw);
    assign miss = sampled & !hit;
    lfsr16 #(3) lf(clk, rst, miss & !has_free, vic);
    wire [2:0] w = has_free ? fw : vic;
    always @* begin
        ntags = tags; nval = val;
        if (miss) begin ntags[w*T +: T] = tag; nval[w] = 1'b1; end
    end
endmodule

module shadow_cand_rrip #(parameter T = 8) (
    input clk, input rst, input sampled, input [T-1:0] tag, input [8*T-1:0] tags, input [7:0] val,
    input [15:0] st, output reg [8*T-1:0] ntags, output reg [7:0] nval, output [15:0] nst, output miss);
    wire hit, has_free; wire [2:0] hw, fw, vic; wire [1:0] ins;
    shadow_lookup #(8, 3, T) lk(tags, val, tag, hit, hw, has_free, fw);
    wire [1:0] op = !sampled ? 2'd0 : hit ? 2'd1 : has_free ? 2'd2 : 2'd3;
    bimodal_insert bi(clk, rst, op[1], ins);
    rrip_core #(8, 3) c(st, op, hit ? hw : fw, ins, nst, vic);
    wire [2:0] w = op == 2'd3 ? vic : fw;
    assign miss = sampled & !hit;
    always @* begin
        ntags = tags; nval = val;
        if (miss) begin ntags[w*T +: T] = tag; nval[w] = 1'b1; end
    end
endmodule

// ---------------- timing wrappers: state of one set in registers ----------------

module fmax_core #(parameter KIND = 0) (input clk, input rst, input [1:0] op_in, input [2:0] way_in,
                                         output reg [2:0] v_out);
    reg [1:0] op; reg [2:0] way;
    reg [23:0] s_lru; reg [6:0] s_plru; reg [15:0] s_rrip;
    wire [23:0] n_lru; wire [6:0] n_plru; wire [15:0] n_rrip; wire [2:0] v0, v1, v2;
    wire [1:0] ins;
    lru_core  #(8, 3) a(s_lru, op, way, n_lru, v0);
    plru_core #(8, 3) b(s_plru, op, way, n_plru, v1);
    bimodal_insert bi(clk, rst, op[1], ins);
    rrip_core #(8, 3) c(s_rrip, op, way, KIND == 3 ? ins : 2'd2, n_rrip, v2);
    always @(posedge clk) begin
        op <= op_in; way <= way_in;
        if (rst) begin s_lru <= 24'o76543210; s_plru <= 0; s_rrip <= 16'hffff; end
        else begin
            if (KIND == 0) s_lru <= n_lru;
            if (KIND == 1) s_plru <= n_plru;
            if (KIND >= 2) s_rrip <= n_rrip;
        end
        v_out <= KIND == 0 ? v0 : KIND == 1 ? v1 : v2;
    end
endmodule

module fmax_shadow3 #(parameter DELAY = 0) (input clk, input rst, input [1:0] op_in, input [2:0] way_in, input [7:0] tag_in,
                     input sampled_in, output reg [2:0] v_out, output [1:0] selected);
    reg [1:0] op; reg [2:0] way; reg [7:0] tag; reg sampled;
    reg [23:0] s_lru, sh_lru; reg [15:0] s_rrip, sh_rrip;
    reg [63:0] t_lru, t_rnd, t_rrp; reg [7:0] v_lru, v_rnd, v_rrp;
    wire [23:0] n_lru, nsh_lru; wire [15:0] n_rrip, nsh_rrip; wire [2:0] victim;
    wire [63:0] nt_lru, nt_rnd, nt_rrp; wire [7:0] nv_lru, nv_rnd, nv_rrp;
    unit_shadow3 #(8, DELAY) u(clk, rst, s_lru, s_rrip, op, way, n_lru, n_rrip, victim,
        sampled, tag, t_lru, v_lru, sh_lru, t_rnd, v_rnd, t_rrp, v_rrp, sh_rrip,
        nt_lru, nv_lru, nsh_lru, nt_rnd, nv_rnd, nt_rrp, nv_rrp, nsh_rrip, selected);
    always @(posedge clk) begin
        op <= op_in; way <= way_in; tag <= tag_in; sampled <= sampled_in;
        if (rst) begin
            s_lru <= 24'o76543210; sh_lru <= 24'o76543210; s_rrip <= 16'hffff; sh_rrip <= 16'hffff;
            t_lru <= 0; t_rnd <= 0; t_rrp <= 0; v_lru <= 0; v_rnd <= 0; v_rrp <= 0;
        end else begin
            s_lru <= n_lru; s_rrip <= n_rrip; sh_lru <= nsh_lru; sh_rrip <= nsh_rrip;
            t_lru <= nt_lru; t_rnd <= nt_rnd; t_rrp <= nt_rrp;
            v_lru <= nv_lru; v_rnd <= nv_rnd; v_rrp <= nv_rrp;
        end
        v_out <= victim;
    end
endmodule
