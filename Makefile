CFLAGS = -c -Wall
CC = gcc

OBJS = main.o parser.o scanner.o reader.o charcode.o token.o error.o symtab.o semantics.o debug.o instructions.o codegen.o optimizer.o

all: kplc 

kplc: ${OBJS}
	${CC} ${OBJS} -o kplc

.PHONY: all clean

%.o: %.c
	${CC} ${CFLAGS} $<
	
clean:
	rm -f *.o *~ kplc kplc.exe tests/*.out
