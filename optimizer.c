/* Tối ưu trên mã đã sinh. Mỗi lượt đánh dấu các lệnh thừa rồi dồn khối lại. */

#include <stdlib.h>
#include <string.h>
#include "codegen.h"
#include "optimizer.h"

/* Lệnh rẽ nhánh có điều kiện chỉ nhảy được khoảng 4096 byte. Mỗi lệnh trong khối dịch
 * thành nhiều nhất 2 lệnh máy (8 byte), nên trong tầm này thì chắc chắn nhảy tới. */
#define MAX_BRANCH_DISTANCE 500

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

/******************* tối ưu dòng điều khiển ******************************/

static int isJump(OpCode op) { return op == OP_J || isConditional(op); }

/* Lệnh thật đầu tiên kể từ vị trí i (bỏ qua các nhãn) */
static int skipLabels(CodeBlock* block, int i) {
  while (i < block->codeCount && block->code[i].op == OP_LABEL) i++;
  return i;
}

/* Đích cuối cùng khi nhảy tới nhãn name: nếu ở đó lại là "j L" thì đi tiếp tới L.
 * Gặp vòng lặp chỉ gồm các lệnh j thì giữ nguyên name. */
static const char* finalTarget(CodeBlock* block, const char* name) {
  const char* target = name;
  int hops, i;
  for (hops = 0; hops <= block->codeCount; hops++) {
    i = skipLabels(block, findLabel(block, target));
    if (i == block->codeCount || block->code[i].op != OP_J) return target;
    target = block->code[i].sym;
  }
  return name;
}

/* goto L1; ... L1: goto L2  thành  goto L2 */
static int threadJumps(CodeBlock* block) {
  int i, distance, changed = 0;
  Instruction* in;
  const char* target;
  for (i = 0; i < block->codeCount; i++) {
    in = &block->code[i];
    if (!isJump(in->op)) continue;
    target = finalTarget(block, in->sym);
    if (strcmp(target, in->sym) == 0) continue;
    distance = abs(findLabel(block, target) - i);
    if (isConditional(in->op) && distance > MAX_BRANCH_DISTANCE) continue;
    memmove(in->sym, target, strlen(target) + 1);
    changed = 1;
  }
  return changed;
}

/* Bỏ lệnh nhảy tới ngay lệnh kế tiếp: giữa nó và nhãn đích chỉ có các nhãn khác */
static int removeJumpsToNext(CodeBlock* block) {
  char* removed = createFlags(block);
  int i, target, count;
  for (i = 0; i < block->codeCount; i++) {
    if (!isJump(block->code[i].op)) continue;
    target = findLabel(block, block->code[i].sym);
    removed[i] = target > i && target < skipLabels(block, i + 1);
  }
  count = compact(block, removed, 0);
  free(removed);
  return count;
}

/* Bỏ nhãn L<n> không có lệnh nào nhảy tới, để hai khối cơ bản liền nhau thành một */
static int removeUnusedLabels(CodeBlock* block) {
  char* keep = createFlags(block);
  int i, count;
  for (i = 0; i < block->codeCount; i++) {
    if (block->code[i].op != OP_LABEL || !isBranchLabel(block->code[i].sym)) keep[i] = 1;
    if (isJump(block->code[i].op)) keep[findLabel(block, block->code[i].sym)] = 1;
  }
  count = compact(block, keep, 1);
  free(keep);
  return count;
}

void optimizeJumps(CodeBlock* block) {
  int changed;
  do {
    changed = threadJumps(block);
    removeUnreachableCode(block);        /* lệnh j trung gian có thể không còn ai tới */
    changed += removeJumpsToNext(block);
    changed += removeUnusedLabels(block);
  } while (changed);
}
