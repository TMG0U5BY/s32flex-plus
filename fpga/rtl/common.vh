// Copyright (c) 2026 xiaoyu and the S32Flex+ contributors
function automatic [31:0] crc2(input [31:0] crc, input [1:0] pair);
 reg [31:0] mid;
 begin
  mid  = (crc >> 1) ^ ((crc[0] ^ pair[0]) ? 32'hedb88320 : 0);
  crc2 = (mid >> 1) ^ ((mid[0] ^ pair[1]) ? 32'hedb88320 : 0);
 end
endfunction

function automatic [5:0] fpp(input [1:0] mode);
 case (mode)
  2'd0: fpp = 6'd8;
  2'd1: fpp = 6'd16;
  2'd2: fpp = 6'd32;
  default: fpp = 6'd0;
 endcase
endfunction

function automatic [11:0] frame_len(input [1:0] mode, input [5:0] count);
 if (count == 0) frame_len = 12'd60;
 else case (mode)
  2'd0: frame_len = 12'd48 + {count, 5'd0};
  2'd1: frame_len = 12'd48 + {count, 6'd0};
  default: frame_len = 12'd48 + {count[4:0], 7'd0};
 endcase
endfunction

function automatic valid_desc(input [31:0] control);
 reg [5:0] maxch;
 begin
  case (control[3:2])
   2'd0: maxch = 6'd40;
   2'd1: maxch = 6'd22;
   2'd2: maxch = 6'd11;
   default: maxch = 6'd0;
  endcase
  valid_desc = control[0] && (maxch != 0) && (control[9:4] <= maxch);
 end
endfunction
