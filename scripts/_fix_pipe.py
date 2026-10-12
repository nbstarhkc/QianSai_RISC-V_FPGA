from pathlib import Path
p = Path('rtl/foe_pipe.v')
t = p.read_text(encoding='utf-8')
t = t.replace(
'    wire [7:0] ra = (m_st != M_IDLE) ? m_i : sidx;\n    wire [31:0] fdat [0:6];',
'    wire [7:0] ra = busy ? m_i : sidx;\n    wire [31:0] f0, f1, f2, f3, f4, f5, f6;')
t = t.replace('.rdata(fdat[gi])', '.rdata(fdat_w[gi])')
# use a flat generate connect instead of array
t = t.replace(
'''        efx_bram_sdp #(.WIDTH(32), .AW(8), .COLW(16)) u_mem (
            .clk(clk), .rclk(clk),
            .we(we_str || we_m), .we_byte(4'hf),
            .waddr({1'b0, wa}), .wdata(wd),
            .re(1'b1), .raddr({1'b0, ra}),
            .rdata(fdat_w[gi])
        );''',
'''        wire [31:0] rdo;
        efx_bram_sdp #(.WIDTH(32), .AW(8), .COLW(16)) u_mem (
            .clk(clk), .rclk(clk),
            .we(we_str || we_m), .we_byte(4'hf),
            .waddr({1'b0, wa}), .wdata(wd),
            .re(1'b1), .raddr({1'b0, ra}),
            .rdata(rdo)
        );
        if (gi == 0) assign f0 = rdo;
        if (gi == 1) assign f1 = rdo;
        if (gi == 2) assign f2 = rdo;
        if (gi == 3) assign f3 = rdo;
        if (gi == 4) assign f4 = rdo;
        if (gi == 5) assign f5 = rdo;
        if (gi == 6) assign f6 = rdo;''')
t = t.replace('r_x   <= fdat[0];\n                    r_y   <= fdat[1];\n                    r_mx  <= fdat[2];\n                    r_my  <= fdat[3];\n                    r_flg <= fdat[4];',
              'r_x   <= f0;\n                    r_y   <= f1;\n                    r_mx  <= f2;\n                    r_my  <= f3;\n                    r_flg <= f4;')
t = t.replace("3'd0: prdata = fdat[0];\n                3'd1: prdata = fdat[1];\n                3'd2: prdata = fdat[2];\n                3'd3: prdata = fdat[3];\n                3'd4: prdata = fdat[4];\n                3'd5: prdata = fdat[5];\n                default: prdata = fdat[6];",
              "3'd0: prdata = f0;\n                3'd1: prdata = f1;\n                3'd2: prdata = f2;\n                3'd3: prdata = f3;\n                3'd4: prdata = f4;\n                3'd5: prdata = f5;\n                default: prdata = f6;")
p.write_text(t, encoding='utf-8')
print('foe_pipe cleaned')
