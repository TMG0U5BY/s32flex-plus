// Copyright (c) 2026 S32 AoIP port contributors
// The S32 has two KSZ8081 PHYs on one MDIO bus: Port A at address 0 and
// Port B at address 3. KSZ8081 address 0 is a broadcast address after reset,
// so both PHYs answer address 0 and the reads collide. After reset, write
// Register 0x16 (Operation Mode Strap Override) bit 9 (B-CAST_OFF) on the
// broadcast address. This sets the bit on both PHYs at once and makes
// address 0 unique for Port A, per the KSZ8081 datasheet. Bit 1 (RMII
// override) must stay 1 on KSZ8081RNA/RND; it is 1 after reset.
module mdio_init #(
    parameter integer WAIT_CYCLES = 2000000 // 20 ms at 100 MHz, after PHY reset
)(
    input clk,
    input run,
    output reg done = 0,
    output reg mdc = 0,
    output reg mdo = 1,
    output reg mdoe = 0
);

    reg [20:0] wait_cnt = 0;
    reg started = 0;
    reg [5:0] div = 0;
    reg [6:0] bitc = 0;
    // 32 ones preamble, ST=01, OP=01 (write), PHY=0, REG=0x16, TA=10,
    // DATA=0x0202: bit 9 B-CAST_OFF=1, and keep bit 1 RMII override=1
    // (KSZ8081RNA/RND reset default; clearing it stops the RMII data path).
    wire [63:0] frame = {32'hFFFFFFFF, 2'b01, 2'b01, 5'd0, 5'h16, 2'b10, 16'h0202};

    always @(posedge clk) begin
        if (!run) begin
            wait_cnt <= 0; started <= 0; done <= 0;
            div <= 0; bitc <= 0; mdc <= 0; mdo <= 1; mdoe <= 0;
        end else if (!done) begin
            if (!started) begin
                mdc <= 0; mdo <= 1; mdoe <= 0;
                if (wait_cnt == WAIT_CYCLES - 1) begin
                    started <= 1; div <= 0; bitc <= 0;
                end else begin
                    wait_cnt <= wait_cnt + 1'b1;
                end
            end else begin
                div <= div + 1'b1;
                if (div == 0) begin
                    mdc <= 0;
                    if (bitc < 64) begin
                        mdo <= frame[63 - bitc];
                        mdoe <= 1;
                    end else begin
                        mdo <= 1;
                        mdoe <= 0;
                    end
                end
                if (div == 32) mdc <= 1;
                if (div == 60) begin
                    if (bitc == 71) begin
                        done <= 1; mdc <= 0; mdoe <= 0;
                    end else begin
                        bitc <= bitc + 1'b1;
                    end
                end
            end
        end else begin
            mdc <= 0; mdo <= 1; mdoe <= 0;
        end
    end
endmodule
