#include "PS2_KB.h"
#include <SPI.h>

#define RDSR  0x05  // Read Status Register
#define WRSR  0x01  // Write Status Register
#define READ  0x03  // Read data from memory
#define WRITE 0x02  // Write data to memory
#define SEQUENTIAL_MODE 0x40  // Status register: one command can cover many bytes

#define CS0_LOW()  (PORTD &= ~_BV(PD7))
#define CS0_HIGH() (PORTD |=  _BV(PD7))
#define CS1_LOW()  (PORTB &= ~_BV(PB0))
#define CS1_HIGH() (PORTB |=  _BV(PB0))

const int CS_PIN_SRAM_00 = 7;
const int CS_PIN_SRAM_01 = 8;
uint32_t SRAM_00_SIZE = 0;
uint32_t SRAM_01_SIZE = 0;
constexpr uint32_t SRAM_TOTAL_SIZE = 65536UL;
uint32_t SPI_SPEED = 8000000;

void writeByte_raw(uint32_t address, byte data, uint8_t cs) 
{
    uint32_t temp_addr = address;
    SPI.beginTransaction(SPISettings(SPI_SPEED, MSBFIRST, SPI_MODE0));
    digitalWrite(cs, LOW);
    SPI.transfer(WRITE);                // Send write instruction
    SPI.transfer((temp_addr >> 8) & 0xFF); // Send high byte of 16-bit address
    SPI.transfer(temp_addr & 0xFF);        // Send low byte of 16-bit address
    SPI.transfer(data);                  // Send data byte
    digitalWrite(cs, HIGH);
    SPI.endTransaction();

    //delay(10);
}

byte readByte_raw(uint32_t address, uint8_t cs) 
{
    uint32_t temp_addr = address;
    SPI.beginTransaction(SPISettings(SPI_SPEED, MSBFIRST, SPI_MODE0));
    digitalWrite(cs, LOW);
    SPI.transfer(READ);                 // Send read instruction
    SPI.transfer((temp_addr >> 8) & 0xFF); // Send high byte of 16-bit address
    SPI.transfer(temp_addr & 0xFF);        // Send low byte of 16-bit address
    byte received = SPI.transfer(0x00);  // Clock out data by sending dummy byte
    digitalWrite(cs, HIGH);
    SPI.endTransaction();
    return received;
    //delay(10);
}

void setSequentialMode(uint8_t cs)
{
    SPI.beginTransaction(SPISettings(SPI_SPEED, MSBFIRST, SPI_MODE0));
    digitalWrite(cs, LOW);
    SPI.transfer(WRSR);
    SPI.transfer(SEQUENTIAL_MODE);
    digitalWrite(cs, HIGH);
    SPI.endTransaction();
}

int32_t test_SRAM_size(uint8_t cs)
{   
    uint8_t zeroByte = 0xAA;
    writeByte_raw(0, zeroByte, cs);
    if(readByte_raw(0, cs) == zeroByte)//continue if memory is confirmed to be reading correctly
    {
        uint32_t addr = 16;
        uint8_t testByte = 0x55;
        uint8_t read = 0;
        while(read != testByte && addr < 65536UL)
        {
            addr = addr * 2;
            writeByte_raw(addr, testByte, cs);
            read = readByte_raw(0, cs);

        }
        if(read == testByte)
        {
            
            return addr;
        }
    }
    Serial.print("\nSRAM MISSING OR MALFUNCTIONING");
    return 0; //return -1 if memory not reading correctly
}



// The program written to SRAM at every VM start. Built by build_c_compiler.py.
const uint8_t prog[] PROGMEM = {
#include "c_compiler_image.h"
};



void setup() 
{
    Serial.begin(115200); 
    delay(2000);
    pinMode(CS_PIN_SRAM_00, OUTPUT);
    pinMode(CS_PIN_SRAM_01, OUTPUT);
    digitalWrite(CS_PIN_SRAM_00, HIGH); // Deselect chip initially
    digitalWrite(CS_PIN_SRAM_01, HIGH); // Deselect chip initially
    SPI.begin();
    setSequentialMode(CS_PIN_SRAM_00);
    setSequentialMode(CS_PIN_SRAM_01);

    Serial.print("\n--------TESTING SPI SRAM 0 ");
    Serial.print("--------");
    SRAM_00_SIZE = test_SRAM_size(CS_PIN_SRAM_00);
    Serial.print("\n--------SRAM 0 SIZE: ");
    Serial.print(SRAM_00_SIZE);
    Serial.print("--------");

    Serial.print("\n--------TESTING SPI SRAM 1");
    Serial.print("--------");
    SRAM_01_SIZE = test_SRAM_size(CS_PIN_SRAM_01);
    Serial.print("\n--------SRAM 1 SIZE: ");
    Serial.print(SRAM_01_SIZE);
    Serial.print("--------");
    
    //while(1){}

    pinMode(4, OUTPUT);
    digitalWrite(4, HIGH);
    
    ps2_keyboard_begin();
}

void writeByte(uint32_t address, byte data)
{
    if(address >= SRAM_00_SIZE + SRAM_01_SIZE) return;
    uint32_t temp_addr = address;
    SPI.beginTransaction(SPISettings(SPI_SPEED, MSBFIRST, SPI_MODE0));
    if(address < SRAM_00_SIZE)
    {
        CS0_LOW();
    }else if(address < SRAM_00_SIZE + SRAM_01_SIZE)
    {
        temp_addr = temp_addr - SRAM_00_SIZE;
        CS1_LOW();
    }
    SPI.transfer(WRITE);                // Send write instruction
    SPI.transfer((temp_addr >> 8) & 0xFF); // Send high byte of 16-bit address
    SPI.transfer(temp_addr & 0xFF);        // Send low byte of 16-bit address
    SPI.transfer(data);                  // Send data byte
    if(address < SRAM_00_SIZE)
    {
        CS0_HIGH();
    }else if(address < SRAM_00_SIZE + SRAM_01_SIZE)
    {
        CS1_HIGH();
    }
    SPI.endTransaction();

    //delay(10);
}

byte readByte(uint32_t address)
{
    if(address >= SRAM_00_SIZE + SRAM_01_SIZE) return 0;
    uint32_t temp_addr = address;
    SPI.beginTransaction(SPISettings(SPI_SPEED, MSBFIRST, SPI_MODE0));
    if(address < SRAM_00_SIZE)
    {
        CS0_LOW();
    }else if(address < SRAM_00_SIZE + SRAM_01_SIZE)
    {
        temp_addr = temp_addr - SRAM_00_SIZE;
        CS1_LOW();
    }
    SPI.transfer(READ);                 // Send read instruction
    SPI.transfer((temp_addr >> 8) & 0xFF); // Send high byte of 16-bit address
    SPI.transfer(temp_addr & 0xFF);        // Send low byte of 16-bit address
    byte received = SPI.transfer(0x00);  // Clock out data by sending dummy byte
    if(address < SRAM_00_SIZE)
    {
        CS0_HIGH();
    }else if(address < SRAM_00_SIZE + SRAM_01_SIZE)
    {
        CS1_HIGH();
    }
    SPI.endTransaction();
    return received;
    //delay(10);
}

// True if all these bytes are on one SRAM chip, so one command can cover them.
bool onOneChip(uint32_t address, uint16_t count)
{
    uint32_t total = SRAM_00_SIZE + SRAM_01_SIZE;
    if(address >= total || count > total - address) return false;
    return address >= SRAM_00_SIZE || address + count <= SRAM_00_SIZE;
}

// Select the chip holding this address and send it a READ or WRITE command.
void beginBurst(uint8_t command, uint32_t address)
{
    SPI.beginTransaction(SPISettings(SPI_SPEED, MSBFIRST, SPI_MODE0));
    if(address < SRAM_00_SIZE)
    {
        CS0_LOW();
    }else
    {
        address = address - SRAM_00_SIZE;
        CS1_LOW();
    }
    SPI.transfer(command);
    SPI.transfer((address >> 8) & 0xFF);
    SPI.transfer(address & 0xFF);
}

void endBurst()
{
    CS0_HIGH();
    CS1_HIGH();
    SPI.endTransaction();
}

// Same result as reading each byte with readByte(), but faster.
void readBytes(uint32_t address, uint8_t *data, uint16_t count)
{
    if(!onOneChip(address, count))
    {
        for(uint16_t i = 0; i < count; i++) data[i] = readByte(address + i);
        return;
    }
    beginBurst(READ, address);
    for(uint16_t i = 0; i < count; i++) data[i] = SPI.transfer(0x00);
    endBurst();
}

// 32-bit values are stored big-endian.
uint32_t readWord(uint32_t address)
{
    uint8_t data[4];
    readBytes(address, data, 4);
    return ((uint32_t)data[0] << 24) | ((uint32_t)data[1] << 16) | ((uint32_t)data[2] << 8) | (uint32_t)data[3];
}

void writeWord(uint32_t address, uint32_t value)
{
    if(!onOneChip(address, 4))
    {
        writeByte(address, value>>24);
        writeByte(address + 1, value>>16);
        writeByte(address + 2, value>>8);
        writeByte(address + 3, value);
        return;
    }
    beginBurst(WRITE, address);
    SPI.transfer(value>>24);
    SPI.transfer(value>>16);
    SPI.transfer(value>>8);
    SPI.transfer(value);
    endBurst();
}

void writeProg()
{
    for(int i = 0; i < sizeof(prog); i++)
    {
        writeByte(i, pgm_read_byte(&prog[i]));   
    }
}


enum { INSTR_CACHE_SIZE = 256 };

enum { REGS_SIZE = 24 };
uint32_t REGS[REGS_SIZE]; 

uint8_t INSTR_CACHE[INSTR_CACHE_SIZE];

uint32_t PC = 0;
uint8_t SP_REG = 22;
uint8_t FP_REG = 23;
uint32_t CACHE_BASE = 0;

void UPD_CACHE()
{
  PC = 0;

  readBytes(CACHE_BASE, INSTR_CACHE, INSTR_CACHE_SIZE);
}

void INC_PC()
{
    PC++;

    if(PC >= INSTR_CACHE_SIZE)
    {
        CACHE_BASE += INSTR_CACHE_SIZE;
        UPD_CACHE();
    }
}

uint8_t FETCH_BYTE()
{
    INC_PC();
    return INSTR_CACHE[PC];
}

int execute_vm()
{
    CACHE_BASE = 0;
    static void *instr_dispatch[] =
    {   
      &&HALT,
      &&LD,
      &&ST,
      &&LDI,
      &&ADD,
      &&SUB,
      &&JMPNZ,
      &&JMPLT,
      &&MUL,
      &&DIVMODU,
      &&DIVMODS,
      &&JMPLTS,
      &&SHL,
      &&SHR,
      &&SAR,
      &&AND,
      &&OR,
      &&XOR,
      &&INC,
      &&DECR,
      &&SEROUT,
      &&MOV,
      &&SERIN,
      &&SERAVAIL,
      &&KBHDN,
      &&MILLIS,
      &&CALL,
      &&RET,
      &&PUSH,
      &&POP,
      &&ENTER,
      &&LEAVE
    };

    UPD_CACHE();
    goto *instr_dispatch[INSTR_CACHE[PC]];

    HALT:
    {
      for(int i = 0; i < REGS_SIZE; i++)
      {
            fprintf(stderr, "\nREG %d = %lu", i, (unsigned long)REGS[i]);
      }

      Serial.print("\nHALTED\n");
      return 1;
    }

    /*LOAD INDIRECT
    1 byte opcode, 1 byte target register, 1 byte register 
    holding the address
    */
    LD:
    {
        uint8_t t_reg = FETCH_BYTE();

        uint8_t a_reg = FETCH_BYTE();
        uint32_t full_word = readWord(REGS[a_reg]); 
        REGS[t_reg] = full_word;

        goto *instr_dispatch[FETCH_BYTE()];

    }

    /*STORE INDIRECT
    1 byte opcode, 1 byte target register, 1 byte register 
    holding the address
    */
    ST:
    {
        uint8_t t_reg = FETCH_BYTE();

        uint8_t a_reg = FETCH_BYTE();
        writeWord(REGS[a_reg], REGS[t_reg]);

        goto *instr_dispatch[FETCH_BYTE()];
    }

    /*LOAD IMMEDIATE
    1 byte opcode, 1 byte target register, 4 bytes immediate 
    holding the address
    */
    LDI:
    {
      uint8_t t_reg = FETCH_BYTE();
   
      uint32_t immediate = 0;
      immediate = immediate | ((0b11111111 & (uint32_t)FETCH_BYTE()) << 24);
      immediate = immediate | ((0b11111111 & (uint32_t)FETCH_BYTE()) << 16);
      immediate = immediate | ((0b11111111 & (uint32_t)FETCH_BYTE()) << 8);
      immediate = immediate | ((0b11111111 & (uint32_t)FETCH_BYTE()));

      REGS[t_reg] = immediate;

      goto *instr_dispatch[FETCH_BYTE()];

    }

    /*ADD
    1 byte opcode, 1 byte register 1, 1 byte register 2, 1 byte store register 
    holding the address
    */
    ADD:
    {
        uint8_t reg_0 = FETCH_BYTE();

        uint8_t reg_1 = FETCH_BYTE();

        uint8_t t_reg = FETCH_BYTE();

        REGS[t_reg] = REGS[reg_0] + REGS[reg_1];

        goto *instr_dispatch[FETCH_BYTE()];
    }

    /*SUB
    1 byte opcode, 1 byte register 1, 1 byte register 2, 1 byte store register 
    holding the address
    */
    SUB:
    {
        uint8_t reg_0 = FETCH_BYTE();

        uint8_t reg_1 = FETCH_BYTE();

        uint8_t t_reg = FETCH_BYTE();

        REGS[t_reg] = REGS[reg_0] - REGS[reg_1];

        goto *instr_dispatch[FETCH_BYTE()];
    }

    JMPNZ:
    {
        uint8_t reg_0 = FETCH_BYTE();

        uint8_t a_reg = FETCH_BYTE();

        if(REGS[reg_0] == 0)
        {
            goto *instr_dispatch[FETCH_BYTE()];
        }

        if(REGS[a_reg] >= CACHE_BASE + INSTR_CACHE_SIZE || REGS[a_reg] < CACHE_BASE)
        {
            CACHE_BASE = REGS[a_reg];
            UPD_CACHE();
        }else
        {
            PC = REGS[a_reg] - CACHE_BASE;
        }

        
        goto *instr_dispatch[INSTR_CACHE[PC]];
    }

    /*JMPLT - IS REGISTER 0 LESS THAN REGISTER 1? IF SO, JUMP.
    1 byte opcode, 1 byte register 1, 1 byte register 2, 1 byte store register 
    holding the address
    */
    JMPLT:
    {
        uint8_t reg_0 = FETCH_BYTE();

        uint8_t reg_1 = FETCH_BYTE();

        uint8_t a_reg = FETCH_BYTE();

        if(REGS[reg_0] >= REGS[reg_1])
        {
            goto *instr_dispatch[FETCH_BYTE()];
        }

        if(REGS[a_reg] >= CACHE_BASE + INSTR_CACHE_SIZE || REGS[a_reg] < CACHE_BASE)
        {
            CACHE_BASE = REGS[a_reg];
            UPD_CACHE();
        }else
        {
            PC = REGS[a_reg] - CACHE_BASE;
        }
        
        goto *instr_dispatch[INSTR_CACHE[PC]];
    }

    MUL:
    {
        uint8_t reg_0 = FETCH_BYTE();

        uint8_t reg_1 = FETCH_BYTE();

        uint8_t t_reg = FETCH_BYTE();

        REGS[t_reg] = REGS[reg_0] * REGS[reg_1];

        goto *instr_dispatch[FETCH_BYTE()];
    }

    DIVMODU:
    {
        uint8_t reg_0 = FETCH_BYTE();

        uint8_t reg_1 = FETCH_BYTE();

        uint8_t t_reg_div = FETCH_BYTE();

        uint8_t t_reg_mod = FETCH_BYTE();

        uint32_t quotient  = REGS[reg_0] / REGS[reg_1];
        uint32_t remainder = REGS[reg_0] % REGS[reg_1];

        REGS[t_reg_div] = quotient;

        REGS[t_reg_mod] = remainder;

        goto *instr_dispatch[FETCH_BYTE()];
    }

    DIVMODS:
    {
        uint8_t reg_0 = FETCH_BYTE();

        uint8_t reg_1 = FETCH_BYTE();

        uint8_t t_reg_div = FETCH_BYTE();

        uint8_t t_reg_mod = FETCH_BYTE();

        int32_t divid  = (int32_t)REGS[reg_0];
        int32_t divis  = (int32_t)REGS[reg_1];

        REGS[t_reg_div] = divid / divis;

        REGS[t_reg_mod] = divid % divis;

        goto *instr_dispatch[FETCH_BYTE()];
    }

    JMPLTS:
    {
        uint8_t reg_0 = FETCH_BYTE();

        uint8_t reg_1 = FETCH_BYTE();

        uint8_t a_reg = FETCH_BYTE();

        int32_t a  = (int32_t)REGS[reg_0];
        int32_t b  = (int32_t)REGS[reg_1]; 

        if(a >= b)
        {
            goto *instr_dispatch[FETCH_BYTE()];
        }

        if(REGS[a_reg] >= CACHE_BASE + INSTR_CACHE_SIZE || REGS[a_reg] < CACHE_BASE)
        {
            CACHE_BASE = REGS[a_reg];
            UPD_CACHE();
        }else
        {
            PC = REGS[a_reg] - CACHE_BASE;
        }
        
        goto *instr_dispatch[INSTR_CACHE[PC]];
    }

    SHR:
    {
        uint8_t reg_0 = FETCH_BYTE();

        uint8_t reg_1 = FETCH_BYTE();

        uint8_t t_reg = FETCH_BYTE();

        REGS[t_reg] = REGS[reg_0] >> REGS[reg_1];

        goto *instr_dispatch[FETCH_BYTE()];
    }

    SHL:
    {
        uint8_t reg_0 = FETCH_BYTE();

        uint8_t reg_1 = FETCH_BYTE();

        uint8_t t_reg = FETCH_BYTE();

        REGS[t_reg] = REGS[reg_0] << REGS[reg_1];

        goto *instr_dispatch[FETCH_BYTE()];
    }

    SAR:
    {
        uint8_t reg_0 = FETCH_BYTE();

        uint8_t reg_1 = FETCH_BYTE();

        uint8_t t_reg = FETCH_BYTE();

        REGS[t_reg] = (int32_t)REGS[reg_0] >> REGS[reg_1];

        goto *instr_dispatch[FETCH_BYTE()];
    }

    AND:
    {
        uint8_t reg_0 = FETCH_BYTE();

        uint8_t reg_1 = FETCH_BYTE();

        uint8_t t_reg = FETCH_BYTE();

        REGS[t_reg] = REGS[reg_0] & REGS[reg_1];

        goto *instr_dispatch[FETCH_BYTE()];
    }

    OR:
    {
        uint8_t reg_0 = FETCH_BYTE();

        uint8_t reg_1 = FETCH_BYTE();

        uint8_t t_reg = FETCH_BYTE();

        REGS[t_reg] = REGS[reg_0] | REGS[reg_1];

        goto *instr_dispatch[FETCH_BYTE()];
    }

    XOR:
    {
        uint8_t reg_0 = FETCH_BYTE();

        uint8_t reg_1 = FETCH_BYTE();

        uint8_t t_reg = FETCH_BYTE();

        REGS[t_reg] = REGS[reg_0] ^ REGS[reg_1];

        goto *instr_dispatch[FETCH_BYTE()];
    }

    INC:
    {
        uint8_t reg_0 = FETCH_BYTE();

        REGS[reg_0] = REGS[reg_0] + 1;

        goto *instr_dispatch[FETCH_BYTE()];
    }

    DECR:
    {
        uint8_t reg_0 = FETCH_BYTE();

        REGS[reg_0] = REGS[reg_0] - 1;

        goto *instr_dispatch[FETCH_BYTE()];
    }

    SEROUT:
    {
        uint8_t reg_0 = FETCH_BYTE();

        // Send the low byte, without formatting, as Serial.write() does.
        // The UART thread drains TX; a full TX ring can stall only this VM thread.
        if(!Serial.write((uint8_t)REGS[reg_0]));

        //Sleep(1);
        goto *instr_dispatch[FETCH_BYTE()];
    }

    MOV:
    {
        uint8_t reg_0 = FETCH_BYTE();

        uint8_t reg_1 = FETCH_BYTE();

        REGS[reg_0] = REGS[reg_1];

        goto *instr_dispatch[FETCH_BYTE()];
    }

    SERIN:
    {
        uint8_t t_reg = FETCH_BYTE();
        // Preserve Arduino read()'s -1, distinct from the valid byte 0xFF.
        REGS[t_reg] = (uint32_t)Serial.read();

        goto *instr_dispatch[FETCH_BYTE()];
    }

    SERAVAIL:
    {
        uint8_t t_reg = FETCH_BYTE();

        REGS[t_reg] = (uint32_t)Serial.available();

        goto *instr_dispatch[FETCH_BYTE()];
    }

    //keyboard held down
    KBHDN:
    {
      uint8_t t_reg = FETCH_BYTE();

      uint8_t code_reg = FETCH_BYTE();

      REGS[t_reg] = ps2_keyboard_key_down(REGS[code_reg]);

      goto *instr_dispatch[FETCH_BYTE()];
    }

    MILLIS:
    {
      uint8_t t_reg = FETCH_BYTE();

      REGS[t_reg] = millis();

      goto *instr_dispatch[FETCH_BYTE()];
    }

    CALL:
    {
        uint8_t a_reg = FETCH_BYTE();

        uint32_t ret_addr = CACHE_BASE + PC + 1;

        REGS[SP_REG] = REGS[SP_REG] - 4;

        writeWord(REGS[SP_REG], ret_addr);

        if(REGS[a_reg] >= CACHE_BASE + INSTR_CACHE_SIZE || REGS[a_reg] < CACHE_BASE)
        {
            CACHE_BASE = REGS[a_reg];
            UPD_CACHE();
        }else
        {
            PC = REGS[a_reg] - CACHE_BASE;
        }
        
        goto *instr_dispatch[INSTR_CACHE[PC]];
    }

    RET:
    {
        uint32_t full_word = readWord(REGS[SP_REG]); 

        REGS[SP_REG] = REGS[SP_REG] + 4;
        
        if(full_word >= CACHE_BASE + INSTR_CACHE_SIZE || full_word < CACHE_BASE)
        {
            CACHE_BASE = full_word;
            UPD_CACHE();
        }else
        {
            PC = full_word - CACHE_BASE;
        }
        
        goto *instr_dispatch[INSTR_CACHE[PC]];
    }

    PUSH:
    {
        uint8_t t_reg = FETCH_BYTE();

        REGS[SP_REG] = REGS[SP_REG] - 4;

        writeWord(REGS[SP_REG], REGS[t_reg]);
        
        goto *instr_dispatch[FETCH_BYTE()];
    }

    POP:
    {
        uint8_t t_reg = FETCH_BYTE();

        uint32_t full_word = readWord(REGS[SP_REG]); 

        REGS[t_reg] = full_word;

        REGS[SP_REG] = REGS[SP_REG] + 4;
        
        goto *instr_dispatch[FETCH_BYTE()];
    }

    ENTER:
    {
        uint8_t size_reg = FETCH_BYTE();

        REGS[SP_REG] = REGS[SP_REG] - 4;

        writeWord(REGS[SP_REG], REGS[FP_REG]);

        REGS[FP_REG] = REGS[SP_REG];

        REGS[SP_REG] = REGS[SP_REG] - REGS[size_reg];
        
        goto *instr_dispatch[FETCH_BYTE()];
    }

    LEAVE:
    {
        REGS[SP_REG] = REGS[FP_REG];
        uint32_t full_word = readWord(REGS[SP_REG]); 
        REGS[FP_REG] = full_word;  
        REGS[SP_REG] = REGS[SP_REG] + 4;
        goto *instr_dispatch[FETCH_BYTE()];
    }

}

void loop() 
{
  Serial.print("\nSTARTING VM\n");
  PC = 0;
  for(int i = 0; i < sizeof(prog); i++)
  {
    writeByte(i, pgm_read_byte(&prog[i]));   
  }
  execute_vm();
}

