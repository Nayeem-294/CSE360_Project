/*
 * Project : Building a Modern Computer System:
 *           Integrating CPU, Memory, Storage and I/O Subsystems
 * Course  : Computer Architecture
 * Language: C99 (Code::Blocks, GCC/MinGW)
 *
 * Model:
 *   CPU     : 4 registers, PC, IR, ALU with overflow detection
 *   Memory  : unified (Von Neumann) RAM holding both program and data
 *   Cache   : direct-mapped, 8 lines x 4 words, write-through,
 *             no-write-allocate
 *   Storage : 64-word disk, persistent in a text file
 *   I/O     : keyboard, screen, DMA controller, completion interrupt
 *   Timing  : simplified cycle costs (illustrative, not real hardware)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <limits.h>
#include <errno.h>

#define RAM_SIZE       256
#define PROGRAM_AREA    64
#define REGISTER_COUNT   4
#define CACHE_LINES      8
#define BLOCK_SIZE       4
#define DISK_SIZE       64
#define DISK_FILE       "computer_disk.txt"

#define HIT_CYCLES       1
#define RAM_CYCLES      10
#define DISK_CYCLES     50
typedef enum {
    OP_HALT, OP_LOADI, OP_LOAD, OP_STORE,
    OP_ADD, OP_SUB, OP_MUL, OP_DIV,
    OP_IN, OP_OUT, OP_JNZ,
    OP_DMA_READ,
    OP_DMA_WRITE,
    OP_WAIT,
    OP_COUNT
} Opcode;

static const char *OP_NAME[OP_COUNT] = {
    "HALT", "LOADI", "LOAD", "STORE", "ADD", "SUB", "MUL", "DIV",
    "IN", "OUT", "JNZ", "DMA_READ", "DMA_WRITE", "WAIT"
};

#define ENCODE(op, a, b, c) \
    (int32_t)(((uint32_t)(op) << 24) | ((uint32_t)(a) << 16) | \
              ((uint32_t)(b) << 8) | (uint32_t)(c))

typedef struct { int32_t reg[REGISTER_COUNT]; int pc; int32_t ir; } CPU;
typedef struct { int valid; int tag; int32_t data[BLOCK_SIZE]; } CacheLine;
typedef struct { int address; int32_t data; const char *control; } Bus;
typedef struct { int active, toRam, disk, ram, count; } DMA;

typedef struct {
    long instructions, cycles;
    long hits, misses, memReads, memWrites;
    long dmaWords, interrupts;
} Stats;

static CPU cpu;
static int32_t ram[RAM_SIZE];
static int32_t disk[DISK_SIZE];
static CacheLine cache[CACHE_LINES];
static Bus bus = { 0, 0, "IDLE" };
static DMA dma;
static int irqPending;
static Stats stats;



static int readInteger(const char *prompt, int32_t *value)
{
    char line[128];
    char *end;
    long long parsed;
    int ch;

    for (;;) {
        printf("%s", prompt);
        fflush(stdout);

        if (fgets(line, sizeof line, stdin) == NULL)
            return 0;

        if (strchr(line, '\n') == NULL && !feof(stdin)) {
            while ((ch = getchar()) != '\n' && ch != EOF) { }
            printf("Input too long. Try again.\n");
            continue;
        }

        errno = 0;
        parsed = strtoll(line, &end, 10);

        if (end != line) {
            while (*end == ' ' || *end == '\t' ||
                   *end == '\r' || *end == '\n')
                end++;
            if (*end == '\0' && errno != ERANGE &&
                parsed >= INT32_MIN && parsed <= INT32_MAX) {
                *value = (int32_t)parsed;
                return 1;
            }
        }
        printf("Invalid integer. Try again.\n");
    }
}

static int readInRange(const char *prompt, int low, int high, int *value)
{
    int32_t v;

    for (;;) {
        if (!readInteger(prompt, &v))
            return 0;
        if (v >= low && v <= high) {
            *value = (int)v;
            return 1;
        }
        printf("Enter a number from %d to %d.\n", low, high);
    }
}



static void loadDisk(void)
{
    FILE *f = fopen(DISK_FILE, "r");
    long long v;
    int i;

    if (f == NULL)
        return;
    for (i = 0; i < DISK_SIZE && fscanf(f, "%lld", &v) == 1; i++)
        if (v >= INT32_MIN && v <= INT32_MAX)
            disk[i] = (int32_t)v;
    fclose(f);
}

static void saveDisk(void)
{
    FILE *f = fopen(DISK_FILE, "w");
    int i;

    if (f == NULL) {
        printf("Storage error: cannot write %s\n", DISK_FILE);
        return;
    }
    for (i = 0; i < DISK_SIZE; i++)
        fprintf(f, "%ld\n", (long)disk[i]);
    fclose(f);
}



static void flushCache(void)
{
    memset(cache, 0, sizeof cache);
}

static void setBus(const char *control, int address, int32_t data)
{
    bus.control = control;
    bus.address = address;
    bus.data = data;
}

static int validAddress(int address)
{
    if (address >= 0 && address < RAM_SIZE)
        return 1;
    printf("Memory error: address %d is out of range.\n", address);
    return 0;
}

static int memoryRead(int address, int32_t *value)
{
    int block, index, tag, offset, i;
    CacheLine *line;

    if (!validAddress(address))
        return 0;

    block  = address / BLOCK_SIZE;
    offset = address % BLOCK_SIZE;
    index  = block % CACHE_LINES;
    tag    = block / CACHE_LINES;
    line   = &cache[index];
    stats.memReads++;

    if (line->valid && line->tag == tag) {
        stats.hits++;
        stats.cycles += HIT_CYCLES;
        printf("    [CACHE HIT ] addr=%d line=%d\n", address, index);
    } else {
        stats.misses++;
        stats.cycles += HIT_CYCLES + RAM_CYCLES;
        for (i = 0; i < BLOCK_SIZE; i++)
            line->data[i] = ram[block * BLOCK_SIZE + i];
        line->valid = 1;
        line->tag = tag;
        printf("    [CACHE MISS] addr=%d, block %d loaded into line %d\n",
               address, block, index);
    }

    *value = line->data[offset];
    setBus("READ", address, *value);
    return 1;
}

static int memoryWrite(int address, int32_t value)
{
    int block, index, tag;

    if (!validAddress(address))
        return 0;

    block = address / BLOCK_SIZE;
    index = block % CACHE_LINES;
    tag   = block / CACHE_LINES;

    ram[address] = value;
    if (cache[index].valid && cache[index].tag == tag)
        cache[index].data[address % BLOCK_SIZE] = value;

    stats.memWrites++;
    stats.cycles += RAM_CYCLES;
    setBus("WRITE", address, value);
    printf("    [BUS WRITE ] addr=%d data=%ld\n", address, (long)value);
    return 1;
}



static int dmaStart(int toRam, int diskAddr, int ramAddr, int count)
{
    if (dma.active) {
        printf("DMA error: controller is busy.\n");
        return 0;
    }
    if (count <= 0 || diskAddr < 0 || ramAddr < 0 ||
        diskAddr + count > DISK_SIZE || ramAddr + count > RAM_SIZE) {
        printf("DMA error: invalid address or word count.\n");
        return 0;
    }
    dma.active = 1;
    dma.toRam = toRam;
    dma.disk = diskAddr;
    dma.ram = ramAddr;
    dma.count = count;
    printf("    [DMA START ] %s, disk=%d ram=%d words=%d\n",
           toRam ? "disk -> RAM" : "RAM -> disk", diskAddr, ramAddr, count);
    return 1;
}

static void dmaStep(void)
{
    if (!dma.active)
        return;

    if (dma.toRam) {
        int block = dma.ram / BLOCK_SIZE;
        ram[dma.ram] = disk[dma.disk];
        cache[block % CACHE_LINES].valid = 0;
        setBus("DMA-WR", dma.ram, ram[dma.ram]);
    } else {
        disk[dma.disk] = ram[dma.ram];
        setBus("DMA-RD", dma.ram, ram[dma.ram]);
    }
    printf("    [DMA       ] moved %ld (RAM %d, disk %d)\n",
           (long)bus.data, dma.ram, dma.disk);

    dma.ram++;
    dma.disk++;
    stats.dmaWords++;

    if (--dma.count == 0) {
        dma.active = 0;
        if (!dma.toRam)
            saveDisk();
        irqPending = 1;
    }
}

static void handleInterrupt(void)
{
    if (!irqPending)
        return;
    irqPending = 0;
    stats.interrupts++;
    stats.cycles += 2;
    printf("    [INTERRUPT ] DMA complete. PC=%d saved, ISR runs, "
           "execution resumes.\n", cpu.pc);
}

static void dmaFinish(void)
{
    while (dma.active) {
        stats.cycles += DISK_CYCLES;
        dmaStep();
    }
    handleInterrupt();
}


static int alu(Opcode op, int32_t x, int32_t y, int32_t *result)
{
    int64_t r;

    switch (op) {
        case OP_ADD: r = (int64_t)x + y; break;
        case OP_SUB: r = (int64_t)x - y; break;
        case OP_MUL: r = (int64_t)x * y; stats.cycles += 2; break;
        case OP_DIV:
            if (y == 0) {
                printf("ALU error: division by zero.\n");
                return 0;
            }
            r = (int64_t)x / y;
            stats.cycles += 9;
            break;
        default:
            return 0;
    }
    if (r < INT32_MIN || r > INT32_MAX) {
        printf("ALU error: arithmetic overflow.\n");
        return 0;
    }
    *result = (int32_t)r;
    return 1;
}


static int execute(void)
{
    uint32_t word = (uint32_t)cpu.ir;
    int op = (int)(word >> 24);
    int a  = (int)((word >> 16) & 0xFF);
    int b  = (int)((word >> 8) & 0xFF);
    int c  = (int)(word & 0xFF);
    int32_t value;

    if (op >= OP_COUNT) {
        printf("CPU error: illegal opcode.\n");
        return -1;
    }
    printf("  [DECODE] %s a=%d b=%d c=%d\n", OP_NAME[op], a, b, c);


    if (((op >= OP_LOADI && op <= OP_JNZ) && a >= REGISTER_COUNT) ||
        ((op >= OP_ADD && op <= OP_DIV) &&
         (b >= REGISTER_COUNT || c >= REGISTER_COUNT))) {
        printf("CPU error: invalid register.\n");
        return -1;
    }

    switch (op) {
        case OP_HALT:
            return 0;
        case OP_LOADI:
            cpu.reg[a] = b;
            break;
        case OP_LOAD:
            if (!memoryRead(b, &cpu.reg[a])) return -1;
            break;
        case OP_STORE:
            if (!memoryWrite(b, cpu.reg[a])) return -1;
            break;
        case OP_ADD: case OP_SUB: case OP_MUL: case OP_DIV:
            if (!alu((Opcode)op, cpu.reg[b], cpu.reg[c], &value)) return -1;
            cpu.reg[a] = value;
            printf("    [ALU       ] R%d = %ld\n", a, (long)value);
            break;
        case OP_IN:
            if (!readInteger("    [KEYBOARD  ] Enter a number: ",
                             &cpu.reg[a]))
                return -1;
            break;
        case OP_OUT:
            printf("    [SCREEN    ] R%d = %ld\n", a, (long)cpu.reg[a]);
            break;
        case OP_JNZ:
            if (cpu.reg[a] != 0)
                cpu.pc = b;
            break;
        case OP_DMA_READ:
            if (!dmaStart(1, a, b, c)) return -1;
            break;
        case OP_DMA_WRITE:
            if (!dmaStart(0, a, b, c)) return -1;
            break;
        case OP_WAIT:
            dmaFinish();
            break;
    }
    return 1;
}

static void printPerformance(void)
{
    double ratio = 0.0, amat = 0.0;

    if (stats.memReads > 0) {
        ratio = (double)stats.hits / stats.memReads;
        amat = HIT_CYCLES + (1.0 - ratio) * RAM_CYCLES;
    }

    printf("\n========== PERFORMANCE REPORT ==========\n");
    printf("Instructions executed : %ld\n", stats.instructions);
    printf("Total clock cycles    : %ld\n", stats.cycles);
    if (stats.instructions > 0)
        printf("CPI                   : %.2f\n",
               (double)stats.cycles / stats.instructions);
    printf("Memory reads / writes : %ld / %ld\n",
           stats.memReads, stats.memWrites);
    printf("Cache hits / misses   : %ld / %ld\n", stats.hits, stats.misses);
    printf("Cache hit ratio       : %.2f %%\n", ratio * 100.0);
    printf("AMAT (reads)          : %.2f cycles (without cache: %d)\n",
           amat, RAM_CYCLES);
    printf("DMA words moved       : %ld\n", stats.dmaWords);
    printf("Interrupts handled    : %ld\n", stats.interrupts);
}

static void runIntegratedSystem(void)
{
    static const int32_t program[] = {

        ENCODE(OP_IN,        0,   0, 0),
        ENCODE(OP_IN,        1,   0, 0),
        ENCODE(OP_STORE,     0, 128, 0),
        ENCODE(OP_STORE,     1, 129, 0),

        ENCODE(OP_DMA_WRITE, 0, 128, 2),
        ENCODE(OP_LOADI,     2,   0, 0),
        ENCODE(OP_LOADI,     3,   1, 0),
        ENCODE(OP_WAIT,      0,   0, 0),

        ENCODE(OP_DMA_READ,  0, 132, 2),
        ENCODE(OP_WAIT,      0,   0, 0),
        ENCODE(OP_LOAD,      0, 132, 0),
        ENCODE(OP_LOAD,      1, 133, 0),

        ENCODE(OP_ADD,       2,   0, 1),
        ENCODE(OP_MUL,       3,   0, 1),
        ENCODE(OP_STORE,     2, 136, 0),
        ENCODE(OP_STORE,     3, 137, 0),
        ENCODE(OP_OUT,       2,   0, 0),
        ENCODE(OP_OUT,       3,   0, 0),

        ENCODE(OP_DMA_WRITE, 2, 136, 2),
        ENCODE(OP_WAIT,      0,   0, 0),
        ENCODE(OP_LOADI,     0,   0, 0),
        ENCODE(OP_LOADI,     1,   5, 0),
        ENCODE(OP_LOADI,     2,   1, 0),
        ENCODE(OP_ADD,       0,   0, 1),
        ENCODE(OP_SUB,       1,   1, 2),
        ENCODE(OP_JNZ,       1,  23, 0),
        ENCODE(OP_OUT,       0,   0, 0),
        ENCODE(OP_HALT,      0,   0, 0)
    };
    int length = (int)(sizeof program / sizeof program[0]);
    int status = 1;

    memset(&cpu, 0, sizeof cpu);
    memset(&dma, 0, sizeof dma);
    memset(&stats, 0, sizeof stats);
    irqPending = 0;
    flushCache();


    memcpy(ram, program, sizeof program);
    printf("\nProgram (%d instructions) loaded into RAM[0..%d].\n",
           length, length - 1);

    while (status == 1) {
        printf("\n[FETCH] PC=%d\n", cpu.pc);
        if (!memoryRead(cpu.pc, &cpu.ir))
            break;
        cpu.pc++;
        stats.instructions++;
        stats.cycles++;

        status = execute();

        if (dma.active) {
            stats.cycles++;
            dmaStep();
        }
        handleInterrupt();
    }

    if (status < 0) {
        dmaFinish();
        printf("\nProgram stopped because of an error.\n");
    } else {
        printf("\nCPU halted normally.\n");
    }
    printPerformance();
}

static int aluMenu(void)
{
    int choice;
    int32_t x, y, result;

    printf("\n1. ADD  2. SUBTRACT  3. MULTIPLY  4. DIVIDE\n");
    if (!readInRange("Operation: ", 1, 4, &choice)) return 0;
    if (!readInteger("Value for R0: ", &x)) return 0;
    if (!readInteger("Value for R1: ", &y)) return 0;

    cpu.reg[0] = x;
    cpu.reg[1] = y;
    if (alu((Opcode)(OP_ADD + choice - 1), x, y, &result)) {
        cpu.reg[2] = result;
        printf("R2 = %ld\n", (long)result);
    }
    return 1;
}

static int memoryMenu(void)
{
    int choice, address, end, i;
    int32_t value;

    printf("\n1. Write  2. Read  3. Show range\n");
    printf("(RAM[0..%d] is overwritten when the program runs)\n",
           PROGRAM_AREA - 1);
    if (!readInRange("Choice: ", 1, 3, &choice)) return 0;
    if (!readInRange("Address (0-255): ", 0, RAM_SIZE - 1, &address))
        return 0;

    if (choice == 1) {
        if (!readInteger("Value: ", &value)) return 0;
        memoryWrite(address, value);
    } else if (choice == 2) {
        if (memoryRead(address, &value))
            printf("RAM[%d] = %ld\n", address, (long)value);
    } else {
        if (!readInRange("Ending address: ", address, RAM_SIZE - 1, &end))
            return 0;
        for (i = address; i <= end; i++)
            printf("RAM[%d] = %ld\n", i, (long)ram[i]);
    }
    return 1;
}

static int storageMenu(void)
{
    int choice, d, r, n, i;
    int32_t value;

    printf("\n1. Write to disk  2. Show disk\n");
    printf("3. DMA disk -> RAM  4. DMA RAM -> disk\n");
    if (!readInRange("Choice: ", 1, 4, &choice)) return 0;

    if (choice == 1) {
        if (!readInRange("Disk address (0-63): ", 0, DISK_SIZE - 1, &d))
            return 0;
        if (!readInteger("Value: ", &value)) return 0;
        disk[d] = value;
        saveDisk();
        printf("Saved.\n");
    } else if (choice == 2) {
        for (i = 0; i < DISK_SIZE; i++)
            printf("D[%02d]=%-12ld%s", i, (long)disk[i],
                   i % 4 == 3 ? "\n" : "");
    } else {
        if (!readInRange("Disk address (0-63): ", 0, DISK_SIZE - 1, &d))
            return 0;
        if (!readInRange("RAM address (0-255): ", 0, RAM_SIZE - 1, &r))
            return 0;
        if (!readInRange("Number of words: ", 1, DISK_SIZE, &n))
            return 0;
        if (dmaStart(choice == 3, d, r, n))
            dmaFinish();
    }
    return 1;
}

static int ioMenu(void)
{
    int choice, r;

    printf("\n1. Keyboard -> register  2. Register -> screen\n");
    if (!readInRange("Choice: ", 1, 2, &choice)) return 0;
    if (!readInRange("Register (0-3): ", 0, REGISTER_COUNT - 1, &r))
        return 0;

    if (choice == 1)
        return readInteger("Value: ", &cpu.reg[r]);
    printf("[SCREEN] R%d = %ld\n", r, (long)cpu.reg[r]);
    return 1;
}

static void showStatus(void)
{
    int i;

    printf("\n========== SYSTEM STATUS ==========\n");
    for (i = 0; i < REGISTER_COUNT; i++)
        printf("R%d = %ld\n", i, (long)cpu.reg[i]);
    printf("PC = %d, IR = 0x%08lX\n", cpu.pc,
           (unsigned long)(uint32_t)cpu.ir);
    printf("Bus: control=%s address=%d data=%ld\n",
           bus.control, bus.address, (long)bus.data);

    printf("\nCache (line: valid, tag, data)\n");
    for (i = 0; i < CACHE_LINES; i++)
        printf("%d: %d, %d, [%ld %ld %ld %ld]\n", i,
               cache[i].valid, cache[i].tag,
               (long)cache[i].data[0], (long)cache[i].data[1],
               (long)cache[i].data[2], (long)cache[i].data[3]);
    printPerformance();
}

int main(void)
{
    int choice, ok = 1;

    loadDisk();

    while (ok) {
        printf("\n============================================\n");
        printf("      MODERN COMPUTER SYSTEM SIMULATOR\n");
        printf("============================================\n");
        printf("1. CPU / ALU Operations\n");
        printf("2. RAM and Cache Operations\n");
        printf("3. Storage and DMA Operations\n");
        printf("4. Input / Output Operations\n");
        printf("5. Run Complete Integrated System\n");
        printf("6. Display System Status\n");
        printf("7. Exit\n");

        if (!readInRange("Enter your choice: ", 1, 7, &choice))
            break;

        switch (choice) {
            case 1: ok = aluMenu(); break;
            case 2: ok = memoryMenu(); break;
            case 3: ok = storageMenu(); break;
            case 4: ok = ioMenu(); break;
            case 5: runIntegratedSystem(); break;
            case 6: showStatus(); break;
            case 7: ok = 0; break;
        }
    }

    printf("\nShutting down simulator. Goodbye!\n");
    return 0;
}
