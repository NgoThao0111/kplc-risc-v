#ifndef __OPTIMIZER_H__
#define __OPTIMIZER_H__

#include "instructions.h"

/* Theo dõi giá trị thanh ghi trong từng khối cơ bản, bỏ các lệnh nạp thừa.
 * Làm dịch chuyển các lệnh trong khối nên chỉ gọi khi đã sinh mã xong. */
void trackValues(CodeBlock* block);

/* Có lệnh nào đọc thanh ghi reg không */
int usesRegister(CodeBlock* block, Register reg);

/* Bỏ các lệnh la ghi vào reg */
void removeWrites(CodeBlock* block, Register reg);

#endif
