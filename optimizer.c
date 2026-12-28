/* Tối ưu trên mã đã sinh. Mỗi lượt đánh dấu các lệnh thừa rồi dồn khối lại. */

#include <stdlib.h>
#include <string.h>
#include "codegen.h"
#include "optimizer.h"

/******************* tiện ích ******************************/

static int isConditional(OpCode op) {
  return op >= OP_BEQ && op <= OP_BLE;
}

/* Vị trí của nhãn trong khối */
static int findLabel(CodeBlock* block, const char* name) {
  int i;
  for (i = 0; i < block->codeCount; i++)
    if (block->code[i].op == OP_LABEL && strcmp(block->code[i].sym, name) == 0) return i;
  codegenError("internal error: unknown label");
  return -1;
}

/* Mảng cờ, mỗi lệnh một cờ, ban đầu bằng 0 */
static char* createFlags(CodeBlock* block) {
  char* flags = (char*) calloc(block->codeCount + 1, 1);
  if (flags == NULL) codegenError("out of memory");
  return flags;
}

/* Chỉ giữ các lệnh có keep[i] = value. Trả về số lệnh đã bỏ. */
static int compact(CodeBlock* block, char* keep, int value) {
  int i, n = 0, removed;
  for (i = 0; i < block->codeCount; i++)
    if (keep[i] == value) block->code[n++] = block->code[i];
  removed = block->codeCount - n;
  block->codeCount = n;
  return removed;
}

/******************* bỏ mã không đến được ******************************/

/* Đánh dấu các lệnh chạy tới được từ lệnh thứ i */
static void markReachable(CodeBlock* block, int i, char* reached) {
  Instruction* in;
  while (i < block->codeCount && !reached[i]) {
    reached[i] = 1;
    in = &block->code[i];
    if (in->op == OP_RET) return;
    if (in->op == OP_J) i = findLabel(block, in->sym);
    else {
      if (isConditional(in->op))
        markReachable(block, findLabel(block, in->sym), reached);
      i++;
    }
  }
}

void removeUnreachableCode(CodeBlock* block) {
  char* reached = createFlags(block);
  int i;
  /* điểm vào: main và mọi thủ tục, hàm; nhãn L<n> chỉ tới được nếu có đường nhảy tới */
  for (i = 0; i < block->codeCount; i++)
    if (block->code[i].op == OP_LABEL && !isBranchLabel(block->code[i].sym))
      markReachable(block, i, reached);
  compact(block, reached, 1);
  free(reached);
}
