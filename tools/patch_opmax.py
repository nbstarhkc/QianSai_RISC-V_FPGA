# -*- coding: utf-8 -*-
"""给像素算子加 op6 = MAX（lighten）：out = max(dst, div255(src*a))。"""
import io

CRL = chr(13) + chr(10)


def patch(p, reps):
    s = io.open(p, encoding='utf-8', newline='').read()
    CR = CRL if CRL in s else '\n'
    for o, n, label in reps:
        o2, n2 = o.replace('\n', CR), n.replace('\n', CR)
        if o2 in s:
            s = s.replace(o2, n2)
            print('  ok:', label)
        else:
            print('  MISS:', label)
    io.open(p, 'w', encoding='utf-8', newline='').write(s)
    return s


op_reps = [
    ("localparam OP_SOLID=3'd0, OP_COPY=3'd1, OP_KEY=3'd2, OP_ALPHA=3'd3,\n           OP_ADD=3'd4,   OP_MOD=3'd5;",
     "localparam OP_SOLID=3'd0, OP_COPY=3'd1, OP_KEY=3'd2, OP_ALPHA=3'd3,\n           OP_ADD=3'd4,   OP_MOD=3'd5,   OP_MAX=3'd6;",
     'op encoding'),

    ("// Modulate: per-channel src*dst, no alpha factors.\nfunction [7:0] mix_mod;",
     "// Lighten/max: the rounded src contribution is saturated AT dst instead of summed\n"
     "// onto it, so overlapping glows cannot blow out to white (dst + src*a hits 255 as\n"
     "// soon as a few sprites overlap). Same src term as ADD, then a compare.\n"
     "function [7:0] mix_max;\n"
     " input [7:0] sv;\n"
     " input [7:0] dv;\n"
     " input [7:0] a;\n"
     " reg [15:0] t;\n"
     " reg [7:0]  c;\n"
     " begin t = sv*a + 16'd127; c = div255(t); mix_max = (c > dv) ? c : dv; end\n"
     "endfunction\n"
     "\n"
     "// Modulate: per-channel src*dst, no alpha factors.\n"
     "function [7:0] mix_mod;",
     'mix_max function'),

    ("wire [31:0] mod_c = {8'hff,",
     "wire [31:0] max_c = {8'hff,\n"
     "                     mix_max(s2_src[23:16], s2_dst[23:16], s2_a),\n"
     "                     mix_max(s2_src[15:8],  s2_dst[15:8],  s2_a),\n"
     "                     mix_max(s2_src[7:0],   s2_dst[7:0],   s2_a)};\n"
     "wire [31:0] mod_c = {8'hff,",
     'max_c wire'),

    ("   // Modulate writes gate on src alpha so soft sprites stamp only where drawn.\n"
     "   OP_MOD:   begin s3_pix<=mod_c;    s3_wr<=(s2_src[31:24]!=0); end",
     "   // Modulate writes gate on src alpha so soft sprites stamp only where drawn.\n"
     "   OP_MOD:   begin s3_pix<=mod_c;    s3_wr<=(s2_src[31:24]!=0); end\n"
     "   // Lighten/max for bullet barrages: write gate matches ADD (contribution != 0).\n"
     "   OP_MAX:   begin s3_pix<=max_c;    s3_wr<=(s2_a!=0); end",
     'case OP_MAX'),

    ("//   MOD (op 5): out = src*dst/255                    [GL_DST_COLOR, GL_ZERO]",
     "//   MOD (op 5): out = src*dst/255                    [GL_DST_COLOR, GL_ZERO]\n"
     "//   MAX (op 6): out = max(dst, src*a/255)            lighten blending: overlapping\n"
     "//               glows stay at the brighter of the two instead of summing to white",
     'header'),
]
s = patch('board/rtl/pixel_operator_v2.v', op_reps)
io.open('rtl/pixel_operator_v2.v', 'w', encoding='utf-8', newline='').write(s)
print('rtl/ 副本已同步')
