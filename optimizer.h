#ifndef __OPTIMIZER_H__
#define __OPTIMIZER_H__

#include "instructions.h"

/* Theo dõi giá trị thanh ghi trong từng khối cơ bản, bỏ các lệnh nạp thừa.
 * globalRegs: s1..s<globalRegs> giữ biến toàn cục nên có thể đổi sau jal; các
 * thanh ghi s còn lại do thủ tục được gọi khôi phục.
 * Làm dịch chuyển các lệnh trong khối nên chỉ gọi khi đã sinh mã xong. */
void trackValues(CodeBlock* block, int globalRegs);

/* Bỏ "li s, 0" khởi tạo biến toàn cục ở đầu main nếu biến được gán trước khi đọc */
void removeDeadInits(CodeBlock* block, int globalRegs);

/* Có lệnh nào đọc thanh ghi reg không */
int usesRegister(CodeBlock* block, Register reg);

/* Bỏ các lệnh la ghi vào reg */
void removeWrites(CodeBlock* block, Register reg);

#endif
