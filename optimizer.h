#ifndef __OPTIMIZER_H__
#define __OPTIMIZER_H__

#include "instructions.h"

/* Các lượt tối ưu trên mã đã sinh. Chúng làm dịch chuyển lệnh trong khối nên chỉ gọi
 * khi đã sinh mã xong và mọi nhãn nhảy đã được điền. */

/* Bỏ các lệnh mà không đường chạy nào đi tới */
void removeUnreachableCode(CodeBlock* block);

/* Nối các lệnh nhảy liên tiếp, bỏ lệnh nhảy tới ngay lệnh kế tiếp và nhãn không dùng */
void optimizeJumps(CodeBlock* block);

/* Bỏ các lệnh tính, nạp, ghi mà kết quả bị ghi đè trước khi được đọc, trong khối cơ bản */
void removeDeadCode(CodeBlock* block);

#endif
