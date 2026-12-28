/* Tối ưu trên mã đã sinh. Mỗi lượt đánh dấu các lệnh thừa rồi dồn khối lại. */

#include <stdlib.h>
#include <string.h>
#include "codegen.h"
#include "optimizer.h"

/* Lệnh rẽ nhánh có điều kiện chỉ nhảy được khoảng 4096 byte. Mỗi lệnh trong khối dịch
 * thành nhiều nhất 2 lệnh máy (8 byte), nên trong tầm này thì chắc chắn nhảy tới. */
#define MAX_BRANCH_DISTANCE 500
#define MAX_DEAD_CELLS 64      /* số ô nhớ sắp bị ghi đè được theo dõi cùng lúc */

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

/******************* bỏ mã chết ******************************/

/* Ô nhớ mà một lệnh lw, sw truy cập */
typedef enum {
  CELL_UNKNOWN,                /* qua con trỏ: phần tử mảng, tham biến, liên kết tĩnh */
  CELL_GLOBAL,                 /* biến toàn cục: offset(nhãn sym) */
  CELL_FRAME,                  /* biến cục bộ, tham số: offset(fp) */
  CELL_STACK                   /* vùng cất thanh ghi: offset(sp) */
} CellKind;

typedef struct {
  CellKind kind;
  const char* sym;
  int offset;
} Cell;

/* Các ô chắc chắn bị ghi đè trước khi được đọc, tính từ vị trí đang xét trở đi */
static Cell deadCells[MAX_DEAD_CELLS];
static int deadCellCount;

static int findDeadCell(Cell* cell) {
  int i;
  for (i = 0; i < deadCellCount; i++)
    if (deadCells[i].kind == cell->kind && deadCells[i].offset == cell->offset &&
        (cell->kind != CELL_GLOBAL || strcmp(deadCells[i].sym, cell->sym) == 0))
      return i;
  return -1;
}

/* Lệnh kết thúc hoặc mở đầu một khối cơ bản */
static int isBlockBoundary(OpCode op) {
  return op == OP_LABEL || op == OP_JAL || op == OP_RET || isJump(op);
}

/* Lệnh ghi thanh ghi rd (với sw thì rd là thanh ghi nguồn) */
static int writesRegister(Instruction* in) {
  return in->rd != R_NONE && in->op != OP_SW;
}

/* Duyệt xuôi: tìm ô nhớ của từng lệnh lw, sw. Biến toàn cục được truy cập bằng
 * "la r, X" rồi off(r), nên phải nhớ thanh ghi nào đang giữ địa chỉ của nhãn nào. */
static void findCells(CodeBlock* block, Cell* cells) {
  const char* address[R_NONE + 1] = {NULL};
  Instruction* in;
  int i;
  for (i = 0; i < block->codeCount; i++) {
    in = &block->code[i];
    if (in->op == OP_LW || in->op == OP_SW) {
      cells[i].offset = in->imm;
      cells[i].sym = address[in->rs1];
      if (in->rs1 == R_FP) cells[i].kind = CELL_FRAME;
      else if (in->rs1 == R_SP) cells[i].kind = CELL_STACK;
      else cells[i].kind = (address[in->rs1] != NULL) ? CELL_GLOBAL : CELL_UNKNOWN;
    }
    if (isBlockBoundary(in->op)) memset(address, 0, sizeof(address));
    else if (writesRegister(in)) address[in->rd] = (in->op == OP_LA) ? in->sym : NULL;
  }
}

/* Lệnh chỉ có tác dụng ghi vào rd, nên bỏ được nếu rd không được đọc. Không bỏ lệnh đổi
 * sp, fp, ra; không bỏ lw qua con trỏ vì chỉ số mảng sai có thể gây lỗi lúc chạy. */
static int isRemovable(Instruction* in, Cell* cell) {
  if (!writesRegister(in) || in->rd < R_T0) return 0;
  return in->op != OP_LW || cell->kind != CELL_UNKNOWN;
}

/* Ghi nhận việc đọc ô nhớ: ô đó không còn là ô chết */
static void readCell(Cell* cell) {
  int i;
  if (cell->kind == CELL_UNKNOWN) deadCellCount = 0;       /* có thể là ô bất kỳ */
  else if ((i = findDeadCell(cell)) >= 0) deadCells[i] = deadCells[--deadCellCount];
}

/* Ghi nhận việc ghi ô nhớ, trả về 1 nếu lệnh ghi đó thừa */
static int writeCell(Cell* cell) {
  if (cell->kind != CELL_GLOBAL && cell->kind != CELL_FRAME) return 0;
  if (findDeadCell(cell) >= 0) return 1;
  if (deadCellCount < MAX_DEAD_CELLS) deadCells[deadCellCount++] = *cell;
  return 0;
}

/* Duyệt ngược. isLive[r] = 1: giá trị của r tại vị trí đang xét còn có thể được đọc.
 * Ở ranh giới khối cơ bản, coi mọi thanh ghi và mọi ô nhớ đều còn được đọc. */
void removeDeadCode(CodeBlock* block) {
  char* removed = createFlags(block);
  Cell* cells = (Cell*) calloc(block->codeCount + 1, sizeof(Cell));
  char isLive[R_NONE + 1];
  Instruction* in;
  int i;

  if (cells == NULL) codegenError("out of memory");
  findCells(block, cells);
  memset(isLive, 1, sizeof(isLive));
  deadCellCount = 0;

  for (i = block->codeCount - 1; i >= 0; i--) {
    in = &block->code[i];
    if (isBlockBoundary(in->op)) {
      memset(isLive, 1, sizeof(isLive));
      deadCellCount = 0;
      continue;
    }
    if (in->op == OP_ECALL) {
      isLive[R_A0] = isLive[R_A7] = 1;
      continue;
    }
    if (in->op == OP_SW) {
      if (writeCell(&cells[i])) { removed[i] = 1; continue; }
      isLive[in->rd] = 1;
    } else {
      if (!isLive[in->rd] && isRemovable(in, &cells[i])) { removed[i] = 1; continue; }
      isLive[in->rd] = 0;
      if (in->rd == R_FP) deadCellCount = 0;               /* off(fp) thành ô khác */
      if (in->op == OP_LW) readCell(&cells[i]);
    }
    isLive[in->rs1] = 1;
    isLive[in->rs2] = 1;
  }
  compact(block, removed, 0);
  free(cells);
  free(removed);
}
