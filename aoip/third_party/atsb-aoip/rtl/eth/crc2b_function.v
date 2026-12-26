// Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors
// Ethernet CRC-32 (reflected form), two bits at a time, first bit in b[0]. Included inside the modules that need it.
//
// How to use it: start with all ones, feed every bit from the first byte of the target address on, and send the complement, bit 0 first. A
// receiver that also feeds the 4 bytes of the FCS ends with the constant 32'hDEBB20E3 if nothing was damaged (RESIDUE in eth_rx.v).
//
// Another FPGA: plain logic, nothing to change. Two bits a call fit RMII. For MII (4 bits) or RGMII/GMII (8 bits) call the same step 4 or 8 times
// in the function: the result is the same, the path is longer.
function [31:0] crc2b(input [31:0] c, input [1:0] b);
    reg [31:0] x;
    begin
        x = c;
        x = (x >> 1) ^ ((x[0] ^ b[0]) ? 32'hEDB88320 : 32'h0);
        x = (x >> 1) ^ ((x[0] ^ b[1]) ? 32'hEDB88320 : 32'h0);
        crc2b = x;
    end
endfunction
