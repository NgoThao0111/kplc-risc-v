#ifndef __OPTIMIZER_H__
#define __OPTIMIZER_H__

#include "instructions.h"

/* Các lượt tối ưu trên mã đã sinh. Chúng làm dịch chuyển lệnh trong khối nên chỉ gọi
 * khi đã sinh mã xong và mọi nhãn nhảy đã được điền. */

/* Bỏ các lệnh mà không đường chạy nào đi tới */
void removeUnreachableCode(CodeBlock* block);

#endif
