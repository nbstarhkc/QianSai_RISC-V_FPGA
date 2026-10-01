`timescale 1ns/1ps
// axi_read_mux 防饿死专项自检（2026-10-01）。
// 场景复现板上死锁：b=扫描输出持续请求（4 拍突发），c=ring 取指（2 拍）与
// a=渲染桥（3 拍）也持续请求。无防饿死时 c/a 永远拿不到 AR（负对照必须 FAIL）；
// 有防饿死时 c/a 须在 32 拍超时后的有限时间内被服务，且 owner FIFO 路由正确
// —— 用三个客户端不同的突发长度（4/2/3 拍）校验每个客户端收到的突发拍数
// 与 last 位置，错路由会立刻暴露。
module tb_read_mux;
	reg clk = 1'b0;
	always #5 clk = ~clk;
	reg reset = 1'b1;
	integer err = 0;

	// ---- DUT ----
	wire [31:0] a_addr, b_addr, c_addr;
	wire [7:0]  a_len, b_len, c_len;
	wire [2:0]  a_size, b_size, c_size;
	wire a_valid, b_valid, c_valid;
	wire a_ready, b_ready, c_ready;
	wire [127:0] a_data, b_data, c_data;
	wire [1:0] a_resp, b_resp, c_resp;
	wire a_last, b_last, c_last, a_rvalid, b_rvalid, c_rvalid;
	wire a_rready = 1'b1, b_rready = 1'b1, c_rready = 1'b1;
	wire [31:0] m_addr;
	wire [7:0] m_len;
	wire [2:0] m_size;
	wire m_valid;
	wire m_ready = 1'b1;               // 从端 AR 立即接受
	wire [127:0] m_data;
	wire [1:0] m_resp;
	wire m_last, m_rvalid;
	wire m_rready = 1'b1;

	axi_read_mux #(.DEPTH(4)) dut (
		.clk(clk), .reset(reset),
		.a_addr(a_addr), .b_addr(b_addr), .c_addr(c_addr), .d_addr(32'b0),
		.a_len(a_len), .b_len(b_len), .c_len(c_len), .d_len(8'd0),
		.a_size(a_size), .b_size(b_size), .c_size(c_size), .d_size(3'd4),
		.a_valid(a_valid), .b_valid(b_valid), .c_valid(c_valid), .d_valid(1'b0),
		.a_ready(a_ready), .b_ready(b_ready), .c_ready(c_ready), .d_ready(),
		.a_data(a_data), .b_data(b_data), .c_data(c_data), .d_data(),
		.a_resp(a_resp), .b_resp(b_resp), .c_resp(c_resp), .d_resp(),
		.a_last(a_last), .b_last(b_last), .c_last(c_last), .d_last(),
		.a_rvalid(a_rvalid), .b_rvalid(b_rvalid), .c_rvalid(c_rvalid), .d_rvalid(),
		.a_rready(a_rready), .b_rready(b_rready), .c_rready(c_rready), .d_rready(1'b1),
		.m_addr(m_addr), .m_len(m_len), .m_size(m_size), .m_valid(m_valid), .m_ready(m_ready),
		.m_data(m_data), .m_resp(m_resp), .m_last(m_last), .m_rvalid(m_rvalid), .m_rready(m_rready)
	);

	// ---- 客户端 BFM：三路持续请求，突发长度互不相同 ----
	assign b_valid = !reset;  assign b_addr = 32'h1000_0000;
	assign b_len = 8'd3;      assign b_size = 3'd4;   // 4 拍
	// c：请求 2 拍突发，完成后停 C_GAP 拍再请求
	reg c_v = 1'b0; integer c_gap = 0;
	localparam C_GAP = 3;
	always @(posedge clk) begin
		if (reset) begin c_v <= 1'b0; c_gap <= 0; end
		else if (!c_v) begin
			if (c_gap >= C_GAP) begin c_v <= 1'b1; c_gap <= 0; end
			else c_gap <= c_gap + 1;
		end else if (c_ready) c_v <= 1'b0;
	end
	assign c_valid = c_v;     assign c_addr = 32'h2000_0000;
	assign c_len = 8'd1;      assign c_size = 3'd4;   // 2 拍
	// a：与 b 一样持续请求（渲染桥不停读背景/纹理）
	assign a_valid = !reset;  assign a_addr = 32'h3000_0000;
	assign a_len = 8'd2;      assign a_size = 3'd4;   // 3 拍

	// ---- 从端模型：AR 按序入队，LAT 拍后按序回 stream，m_last 在末拍 ----
	localparam LAT = 4;
	reg [7:0] qlen [0:7];
	integer qh = 0, qt = 0, qcnt = 0;
	reg [31:0] lat_cnt = 0;
	reg streaming = 1'b0;
	reg [7:0] beats_left = 8'd0;
	reg [127:0] beat = 128'd0;
	always @(posedge clk) begin
		if (reset) begin
			qh <= 0; qt <= 0; qcnt <= 0; lat_cnt <= 0;
			streaming <= 1'b0; beats_left <= 8'd0; beat <= 128'd0;
		end else begin
			if (m_valid && m_ready) begin
				qlen[qt] <= m_len; qt <= (qt + 1) % 8; qcnt <= qcnt + 1;
			end
			if (!streaming) begin
				if (qcnt != 0) begin
					if (lat_cnt >= LAT) begin
						streaming <= 1'b1; beats_left <= qlen[qh] + 8'd1; lat_cnt <= 0;
					end else lat_cnt <= lat_cnt + 1;
				end else lat_cnt <= 0;
			end else if (m_rready) begin
				beat <= beat + 128'd1;
				beats_left <= beats_left - 8'd1;
				if (beats_left == 8'd1) begin
					streaming <= 1'b0; qh <= (qh + 1) % 8; qcnt <= qcnt - 1;
				end
			end
		end
	end
	assign m_rvalid = streaming;
	assign m_last   = streaming && (beats_left == 8'd1);
	assign m_data   = beat;
	assign m_resp   = 2'b00;

	// ---- 监控：每路突发拍数必须等于 len+1，last 恰在末拍 ----
	integer bb = 0, cb = 0, ab = 0;
	integer b_bursts = 0, c_bursts = 0, a_bursts = 0;
	always @(posedge clk) begin
		if (!reset) begin
			if (b_rvalid) begin
				if (b_last) begin
					if (bb != 3) begin $display("FAIL: b burst %0d beats (expect 4)", bb + 1); err = err + 1; end
					b_bursts <= b_bursts + 1; bb <= 0;
				end else bb <= bb + 1;
			end
			if (c_rvalid) begin
				if (c_last) begin
					if (cb != 1) begin $display("FAIL: c burst %0d beats (expect 2)", cb + 1); err = err + 1; end
					c_bursts <= c_bursts + 1; cb <= 0;
				end else cb <= cb + 1;
			end
			if (a_rvalid) begin
				if (a_last) begin
					if (ab != 2) begin $display("FAIL: a burst %0d beats (expect 3)", ab + 1); err = err + 1; end
					a_bursts <= a_bursts + 1; ab <= 0;
				end else ab <= ab + 1;
			end
		end
	end

	reg done = 1'b0;
	always @(posedge clk) begin
		if (!reset && !done && c_bursts >= 3 && a_bursts >= 2 && b_bursts >= 10) begin
			done <= 1'b1;
			if (err != 0) $display("FAIL: err=%0d c=%0d a=%0d b=%0d", err, c_bursts, a_bursts, b_bursts);
			else $display("PASS: c_bursts=%0d a_bursts=%0d b_bursts=%0d", c_bursts, a_bursts, b_bursts);
			$finish;
		end
	end
	initial begin
		#3_000_000;
		$display("WATCHDOG: c_bursts=%0d a_bursts=%0d b_bursts=%0d err=%0d", c_bursts, a_bursts, b_bursts, err);
		$display("FAIL: watchdog timeout (c/a starved)");
		$finish;
	end

	initial begin
		repeat (12) @(posedge clk);
		reset <= 1'b0;
	end
endmodule
