`timescale 1ns/1ps
module usb_gamepad_host #(parameter AUTONOMOUS=1) (
    input pclk, input uclk, input reset, input locked,
    input [7:0] paddr, input psel, input penable, input pwrite,
    input [31:0] pwdata, output [31:0] prdata,
    output pready, output pslverror,
    input dp_in, input dm_in,
    output dp_out, output dm_out, output oe
);
    wire arst = reset || !locked;
    reg [2:0] preset, ureset;
    always @(posedge pclk or posedge arst)
        if (arst) preset<=7; else preset<={preset[1:0],1'b0};
    always @(posedge uclk or posedge arst)
        if (arst) ureset<=7; else ureset<={ureset[1:0],1'b0};
    wire awv, awr, wv, wr, bv, br, arv, arr, rv, rr;
    wire [31:0] awa, wd, ara, rd, bridge_data;
    wire [3:0] ws;
    wire [1:0] bs, rs;
    wire bridge_ready, bridge_error;
    generate if(AUTONOMOUS) begin : autonomous
    wire req, write_op, done, error, configured, valid;
    wire [7:0] addr, lt, rt, debug_state;
    wire [31:0] data, result, game_state, reports, errors;
    wire [15:0] buttons, lx, ly, rx, ry;
    wire [127:0] snapshot;
    /* Host-to-device request. wr1 is a one-cycle strobe: a bare psel/penable
       gate would fire once per APB phase, and each phase toggles the request, so
       the two toggles would cancel and the transfer would never happen. */
    wire [7:0] out_ok, out_fail;
    wire out_pending, out_ack;
    wire [7:0] out_level;
    wire [12:0] out_cmd;
    reg rumble_wr_d;
    wire rumble_wr = psel && penable && pwrite;
    /* One-cycle strobes: the bare APB phase lasts two cycles, and each cycle
       would toggle the request, so the two toggles would cancel and the
       transfer would never happen. */
    wire rumble_wr1 = rumble_wr && !rumble_wr_d && (paddr==8'hb0);
    wire rumble_cmd = rumble_wr && !rumble_wr_d && (paddr==8'hb4);
    always @(posedge pclk or posedge preset[2])
        if(preset[2]) rumble_wr_d<=0; else rumble_wr_d<=rumble_wr;
    usb_gamepad_auto controller (
        .clk(uclk),.reset(ureset[2]),.io_req(req),.io_write(write_op),
        .io_addr(addr),.io_data(data),.io_done(done),.io_error(error),.io_result(result),
        .game_state(game_state),.reports(reports),.errors(errors),.buttons(buttons),
        .lx(lx),.ly(ly),.rx(rx),.ry(ry),.lt(lt),.rt(rt),
        .configured(configured),.valid(valid),.debug_state(debug_state),
        .out_pending(out_pending),.out_level(out_level),.out_cmd(out_cmd),
        .out_ack(out_ack),.out_ok(out_ok),.out_fail(out_fail)
    );
    usb_gamepad_outbox outbox (
        .uclk(uclk),.pclk(pclk),.ureset(ureset[2]),.preset(preset[2]),
        .wr1(rumble_wr1),.level_p(pwdata[15:0]),.wr_cmd(rumble_cmd),.cmd_p(pwdata[12:0]),
        .pending(out_pending),.level_u(out_level),.cmd_u(out_cmd),.ack(out_ack)
    );
    usb_host_reg_io master (
        .clk(uclk),.reset(ureset[2]),.req(req),.write_op(write_op),.addr(addr),.data(data),
        .done(done),.error(error),.result(result),
        .awvalid(awv),.awaddr(awa),.awready(awr),.wvalid(wv),.wdata(wd),
        .wstrb(ws),.wready(wr),.bvalid(bv),.bresp(bs),.bready(br),
        .arvalid(arv),.araddr(ara),.arready(arr),.rvalid(rv),.rdata(rd),.rresp(rs),.rready(rr)
    );
    usb_gamepad_snapshot mailbox (
        .uclk(uclk),.pclk(pclk),.ureset(ureset[2]),.preset(preset[2]),
        .data_u({ {out_ok,out_fail,rx},                                /* 0x8c */
                  {ly[15:8],lx[15:8],ry},                              /* 0x88 */
                  {errors[7:0],rt,buttons},                            /* 0x84 */
                  {game_state[23:0],reports[7:0]} }),                  /* 0x80 */
        .data_p(snapshot)
    );
    /* Four words instead of seven: the design sits at 100% of its logic cells,
       and the mailbox costs two flip-flops per bit. Left stick drops to its top
       byte - which is already the Q8 scale the games use - the counters narrow,
       and the right stick keeps all 16 bits because the motion page needs that
       resolution. A write to b0 is the rumble level; nothing else takes writes. */
    assign prdata=paddr==8'hfc ? 32'h50414432 :
        paddr==8'h80 ? snapshot[31:0] : paddr==8'h84 ? snapshot[63:32] :
        paddr==8'h88 ? snapshot[95:64] : paddr==8'h8c ? snapshot[127:96] : 0;
    assign pready=1'b1;
    assign pslverror=psel && penable && pwrite && paddr!=8'hb0 && paddr!=8'hb4;
    end else begin : diagnostic
    wire local_reg = paddr == 8'hfc;
    assign prdata = local_reg ? 32'h55534231 : bridge_data;
    assign pready = local_reg || preset[2] || bridge_ready;
    assign pslverror = !local_reg && (preset[2] || bridge_error);
    apb_usb_cdc bridge (
        .pclk(pclk),.uclk(uclk),.arst(arst),.paddr(paddr),
        .psel(psel && !local_reg && !preset[2]),.penable(penable),
        .pwrite(pwrite),.pwdata(pwdata),.prdata(bridge_data),
        .pready(bridge_ready),.pslverror(bridge_error),
        .awvalid(awv),.awaddr(awa),.awready(awr),.wvalid(wv),.wdata(wd),
        .wstrb(ws),.wready(wr),.bvalid(bv),.bresp(bs),.bready(br),
        .arvalid(arv),.araddr(ara),.arready(arr),.rvalid(rv),.rdata(rd),
        .rresp(rs),.rready(rr)
    );
    end endgenerate
    wire [7:0] txdata, rxdata;
    wire txvalid, txready, rxvalid, rxactive, rxerror;
    wire [1:0] opmode, xcvr, lines;
    wire term, pdp, pdm, oen;
    usbh_host #(.USB_CLK_FREQ(48000000)) host (
        .clk_i(uclk),.rst_i(ureset[2]),
        .cfg_awvalid_i(awv),.cfg_awaddr_i(awa),.cfg_awready_o(awr),
        .cfg_wvalid_i(wv),.cfg_wdata_i(wd),.cfg_wstrb_i(ws),.cfg_wready_o(wr),
        .cfg_bvalid_o(bv),.cfg_bresp_o(bs),.cfg_bready_i(br),
        .cfg_arvalid_i(arv),.cfg_araddr_i(ara),.cfg_arready_o(arr),
        .cfg_rvalid_o(rv),.cfg_rdata_o(rd),.cfg_rresp_o(rs),.cfg_rready_i(rr),
        .utmi_data_in_i(rxdata),.utmi_txready_i(txready),.utmi_rxvalid_i(rxvalid),
        .utmi_rxactive_i(rxactive),.utmi_rxerror_i(rxerror),.utmi_linestate_i(lines),
        .utmi_data_out_o(txdata),.utmi_txvalid_o(txvalid),.utmi_op_mode_o(opmode),
        .utmi_xcvrselect_o(xcvr),.utmi_termselect_o(term),
        .utmi_dppulldown_o(pdp),.utmi_dmpulldown_o(pdm),.intr_o()
    );
    usb_fs_phy phy (
        .clk_i(uclk),.rst_i(ureset[2]),.utmi_data_out_i(txdata),
        .utmi_txvalid_i(txvalid),.utmi_op_mode_i(opmode),.utmi_xcvrselect_i(xcvr),
        .utmi_termselect_i(term),.utmi_dppulldown_i(pdp),.utmi_dmpulldown_i(pdm),
        .utmi_data_in_o(rxdata),.utmi_txready_o(txready),.utmi_rxvalid_o(rxvalid),
        .utmi_rxactive_o(rxactive),.utmi_rxerror_o(rxerror),.utmi_linestate_o(lines),
        .usb_rx_rcv_i(dp_in && !dm_in),.usb_rx_dp_i(dp_in),.usb_rx_dn_i(dm_in),
        .usb_reset_assert_i(1'b0),.usb_tx_dp_o(dp_out),.usb_tx_dn_o(dm_out),
        .usb_tx_oen_o(oen),.usb_reset_detect_o(),.usb_en_o()
    );
    // Efinix peripheral GPIO uses active-high output enable.
    assign oe = !oen && !ureset[2] && locked && !reset;
endmodule
