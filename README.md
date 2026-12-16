# Building a Modern Computer System: Integrating CPU, Memory, Storage and I/O Subsystems

A C99 console simulator for the *Computer Architecture* course project. It integrates the main subsystems of a computer: **CPU, memory (RAM + cache), storage and I/O**.

## Features
- **CPU**: 4 registers, PC, IR, ALU (ADD, SUB, MUL, DIV) with overflow and divide-by-zero detection
- **Von Neumann memory**: one 256-word RAM holds both program and data
- **Cache**: direct-mapped, 8 lines x 4 words, write-through, no-write-allocate
- **Storage**: 64-word disk saved in `computer_disk.txt` (persists between runs)
- **I/O**: keyboard input, screen output, DMA controller and completion interrupt
- **Performance report**: instructions, cycles, CPI, cache hit ratio, AMAT, DMA words, interrupts
- Simplified cycle costs (illustrative, not real hardware)

## How it works
The simulator follows the Von Neumann model: program and data share one RAM, and the CPU repeats a Fetch, Decode, Execute cycle until `HALT` or an error.

## Build and run
```bash
gcc -std=c99 -Wall -Wextra -o simulator 360Project.c
./simulator
```
On Windows (MinGW): `gcc -std=c99 -o simulator.exe 360Project.c` then `simulator.exe`. It also builds in Code::Blocks.

## Menu
1. CPU / ALU operations
2. RAM and cache operations
3. Storage and DMA operations
4. Input / output operations
5. Run complete integrated system (fetch-decode-execute with DMA and interrupt)
6. Display system status
7. Exit

## Instruction format
Each instruction is a 32-bit word: `| opcode (8) | a (8) | b (8) | c (8) |`

| Opcode | Meaning |
|---|---|
| HALT | Stop the CPU |
| LOADI a,b | R[a] = b |
| LOAD a,b | R[a] = RAM[b] (through cache) |
| STORE a,b | RAM[b] = R[a] |
| ADD/SUB/MUL/DIV a,b,c | R[a] = R[b] op R[c] |
| IN a / OUT a | Keyboard to R[a] / R[a] to screen |
| JNZ a,b | If R[a] != 0 then PC = b |
| DMA_READ d,r,n | Disk to RAM, n words |
| DMA_WRITE d,r,n | RAM to disk, n words |
| WAIT | Wait for the DMA interrupt |

## Limitations
Single core, no pipeline, no virtual memory, simplified timing, tiny memory sizes.

## Course
Computer Architecture, final project.

## Authors (Group 09, Section 04)
| Student ID | Name |
|---|---|
| 2024-1-60-294 | Nayeem Ahmed |
| 2023-3-60-576 | Ahmed Khan |
| 2023-3-60-238 | Omar Mostofa |
| 2023-3-60-614 | Al Muktadir Leon |

- Course: Computer Architecture (CSE360), East West University
- Instructor: Md Masud Rana
