/*
 * @copyright (c) 2008, Hedspi, Hanoi University of Technology
 * @author Huu-Duc Nguyen
 * @version 1.0
 */

#ifndef __CODEGEN_H__
#define __CODEGEN_H__

#include "symtab.h"
#include "instructions.h"

/* Moi khung co 2 tu danh rieng: -4(fp) = ra, -8(fp) = fp cu (lien ket dong).
   Tham so va bien cuc bo dat tiep o -12(fp), -16(fp), ... */
#define RESERVED_WORDS 2
#define WORD_BYTES 4
#define MAX_ARGUMENTS 8
#define NUM_TEMP_REGISTERS 7

#define PROCEDURE_PARAM_COUNT(proc) (proc->procAttrs->paramCount)
#define PROCEDURE_SCOPE(proc) (proc->procAttrs->scope)
#define PROCEDURE_FRAME_SIZE(proc) (proc->procAttrs->scope->frameSize)

#define FUNCTION_PARAM_COUNT(func) (func->funcAttrs->paramCount)
#define FUNCTION_SCOPE(func) (func->funcAttrs->scope)
#define FUNCTION_FRAME_SIZE(func) (func->funcAttrs->scope->frameSize)

#define PROGRAM_SCOPE(prog) (prog->progAttrs->scope)
#define PROGRAM_FRAME_SIZE(prog) (prog->progAttrs->scope->frameSize)

#define VARIABLE_OFFSET(var) (var->varAttrs->localOffset)
#define VARIABLE_SCOPE(var) (var->varAttrs->scope)

#define PARAMETER_OFFSET(param) (param->paramAttrs->localOffset)
#define PARAMETER_SCOPE(param) (param->paramAttrs->scope)

/* offset (tinh theo byte, so voi fp) cua cac o danh rieng trong khung */
#define RETURN_ADDRESS_OFFSET (-4)
#define DYNAMIC_LINK_OFFSET (-8)
#define RETURN_VALUE_OFFSET 0
#define STATIC_LINK_OFFSET 3

int computeNestedLevel(Scope* scope);

void genVariableAddress(Object* var);
void genVariableValue(Object* var);

void genParameterAddress(Object* param);
void genParameterValue(Object* param);

void genReturnValueAddress(Object* func);
void genReturnValueValue(Object* func);

void genPredefinedProcedureCall(Object* proc);
void genProcedureCall(Object* proc);

void genPredefinedFunctionCall(Object* func);
void genFunctionCall(Object* func);

void genEcall();
void genLi(Register regCode, int value);
void genLabel(const char* l);
void genSyscall(int v);

/* ---- cac ham sinh ma RISC-V moi ---- */
void genVariableDecl(Object* var);
void genPrologue(Object* owner);
void genLValueAddress(Object* obj);
void genLValueValue(Object* obj);
void genAssignment(Object* obj);
void genArrayElementAddress(int elementSize);
void genADI(int imm);
void genPassArguments(CodeAddress* argStarts, int argCount);
CodeAddress newLabel(void);
void genLabelL(CodeAddress label);

void genLA(int level, int offset);
void genLV(int level, int offset);
void genLC(WORD constant);
void genLI(void);
void genINT(int delta);
void genDCT(int delta);
Instruction* genJ(CodeAddress label);
Instruction* genFJ(CodeAddress label);
void genHL(void);
void genST(void);
void genCALL(int level, CodeAddress label);
void genEP(void);
void genEF(void);
void genRC(void);
void genRI(void);
void genWRC(void);
void genWRI(void);
void genWLN(void);
void genAD(void);
void genSB(void);
void genML(void);
void genDV(void);
void genNEG(void);
void genCV(void);
void genEQ(void);
void genNE(void);
void genGT(void);
void genGE(void);
void genLT(void);
void genLE(void);

void updateJ(Instruction* jmp, CodeAddress label);
void updateFJ(Instruction* jmp, CodeAddress label);

CodeAddress getCurrentCodeAddress(void);
int isPredefinedProcedure(Object* proc);
int isPredefinedFunction(Object* func);

void initCodeBuffer(void);
void printCodeBuffer(void);
void cleanCodeBuffer(void);

int serialize(char* fileName);

#endif
