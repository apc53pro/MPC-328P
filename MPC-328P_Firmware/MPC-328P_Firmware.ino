#include "PS2_KB.h"
#include <SPI.h>

#define RDSR  0x05  // Read Status Register
#define WRSR  0x01  // Write Status Register
#define READ  0x03  // Read data from memory
#define WRITE 0x02  // Write data to memory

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



uint8_t prog[] = {0x03, 0x00, 0x00, 0x00, 0x00, 0x01, 0x03, 0x01, 0x00, 0x00, 0x00, 0x00, 0x03, 0x10, 0x00, 0x00,
    0x00, 0x18, 0x03, 0x11, 0x00, 0x00, 0x00, 0x04, 0x03, 0x12, 0x00, 0x00, 0x02, 0xDA, 0x03, 0x13,
    0x00, 0x00, 0x03, 0x2A, 0x15, 0x05, 0x01, 0x03, 0x06, 0x00, 0x00, 0x03, 0x2A, 0x03, 0x0F, 0x00,
    0x00, 0x00, 0x3C, 0x03, 0x0E, 0x00, 0x00, 0x02, 0xA6, 0x06, 0x00, 0x0E, 0x03, 0x02, 0x00, 0x00,
    0x02, 0xF3, 0x15, 0x03, 0x01, 0x15, 0x04, 0x01, 0x15, 0x14, 0x01, 0x03, 0x0E, 0x00, 0x00, 0x01,
    0x8D, 0x06, 0x00, 0x0E, 0x03, 0x06, 0x00, 0x00, 0x02, 0xC6, 0x15, 0x08, 0x01, 0x15, 0x09, 0x00,
    0x01, 0x07, 0x06, 0x18, 0x0A, 0x07, 0x05, 0x01, 0x0A, 0x0A, 0x0F, 0x0A, 0x09, 0x0A, 0x10, 0x0A,
    0x08, 0x08, 0x04, 0x06, 0x11, 0x06, 0x04, 0x09, 0x09, 0x09, 0x11, 0x06, 0x12, 0x0A, 0x03, 0x0E,
    0x00, 0x00, 0x00, 0x60, 0x06, 0x0A, 0x0E, 0x11, 0x08, 0x05, 0x0A, 0x0F, 0x08, 0x0A, 0x0A, 0x15,
    0x05, 0x08, 0x03, 0x0E, 0x00, 0x00, 0x00, 0xB9, 0x06, 0x0A, 0x0E, 0x16, 0x07, 0x03, 0x08, 0x00,
    0x00, 0x00, 0x3F, 0x11, 0x07, 0x08, 0x0A, 0x03, 0x0E, 0x00, 0x00, 0x00, 0x54, 0x06, 0x0A, 0x0E,
    0x03, 0x0E, 0x00, 0x00, 0x01, 0x8D, 0x06, 0x00, 0x0E, 0x03, 0x07, 0x00, 0x00, 0x00, 0x10, 0x0F,
    0x0A, 0x07, 0x08, 0x03, 0x0E, 0x00, 0x00, 0x00, 0x3C, 0x06, 0x08, 0x0E, 0x03, 0x0E, 0x00, 0x00,
    0x00, 0x54, 0x06, 0x04, 0x0E, 0x15, 0x06, 0x12, 0x0F, 0x0A, 0x00, 0x08, 0x03, 0x0E, 0x00, 0x00,
    0x00, 0xF6, 0x06, 0x08, 0x0E, 0x0D, 0x0A, 0x00, 0x0A, 0x04, 0x06, 0x11, 0x06, 0x03, 0x0E, 0x00,
    0x00, 0x00, 0xD8, 0x06, 0x00, 0x0E, 0x01, 0x07, 0x06, 0x04, 0x02, 0x07, 0x0C, 0x01, 0x0B, 0x0C,
    0x0D, 0x0B, 0x10, 0x0B, 0x03, 0x07, 0x00, 0x00, 0x00, 0x23, 0x11, 0x0B, 0x07, 0x0A, 0x03, 0x0E,
    0x00, 0x00, 0x01, 0x20, 0x06, 0x0A, 0x0E, 0x03, 0x0E, 0x00, 0x00, 0x00, 0x54, 0x06, 0x00, 0x0E,
    0x03, 0x07, 0x00, 0x00, 0x00, 0x45, 0x11, 0x0B, 0x07, 0x0A, 0x03, 0x0E, 0x00, 0x00, 0x01, 0x54,
    0x06, 0x0A, 0x0E, 0x03, 0x0E, 0x00, 0x00, 0x01, 0x51, 0x06, 0x03, 0x0E, 0x03, 0x06, 0x00, 0x00,
    0x03, 0x60, 0x03, 0x0F, 0x00, 0x00, 0x00, 0x54, 0x03, 0x0E, 0x00, 0x00, 0x02, 0xA6, 0x06, 0x00,
    0x0E, 0x15, 0x04, 0x00, 0x15, 0x02, 0x0C, 0x12, 0x14, 0x03, 0x07, 0x00, 0x00, 0x00, 0x4B, 0x11,
    0x0B, 0x07, 0x0A, 0x03, 0x0E, 0x00, 0x00, 0x01, 0x8D, 0x06, 0x0A, 0x0E, 0x03, 0x0E, 0x00, 0x00,
    0x01, 0x8D, 0x06, 0x03, 0x0E, 0x15, 0x03, 0x00, 0x03, 0x06, 0x00, 0x00, 0x03, 0x72, 0x03, 0x0F,
    0x00, 0x00, 0x01, 0x8D, 0x03, 0x0E, 0x00, 0x00, 0x02, 0xA6, 0x06, 0x00, 0x0E, 0x03, 0x06, 0x00,
    0x00, 0x02, 0xEA, 0x03, 0x0D, 0x00, 0x00, 0x00, 0x08, 0x01, 0x0B, 0x06, 0x0D, 0x0B, 0x10, 0x0B,
    0x11, 0x06, 0x02, 0x0A, 0x03, 0x0E, 0x00, 0x00, 0x01, 0xBC, 0x06, 0x0A, 0x0E, 0x03, 0x0B, 0x00,
    0x00, 0x00, 0x40, 0x03, 0x0E, 0x00, 0x00, 0x01, 0xE7, 0x06, 0x00, 0x0E, 0x03, 0x0E, 0x00, 0x00,
    0x01, 0xCE, 0x06, 0x03, 0x0E, 0x03, 0x0E, 0x00, 0x00, 0x01, 0xE7, 0x06, 0x00, 0x0E, 0x03, 0x07,
    0x00, 0x00, 0x00, 0x4B, 0x11, 0x0B, 0x07, 0x0A, 0x03, 0x0E, 0x00, 0x00, 0x01, 0xE7, 0x06, 0x0A,
    0x0E, 0x03, 0x0B, 0x00, 0x00, 0x00, 0x2E, 0x14, 0x0B, 0x12, 0x06, 0x13, 0x0D, 0x03, 0x0E, 0x00,
    0x00, 0x01, 0x99, 0x06, 0x0D, 0x0E, 0x03, 0x07, 0x00, 0x00, 0x00, 0x0D, 0x14, 0x07, 0x03, 0x07,
    0x00, 0x00, 0x00, 0x0A, 0x14, 0x07, 0x11, 0x06, 0x13, 0x0A, 0x03, 0x0E, 0x00, 0x00, 0x01, 0x93,
    0x06, 0x0A, 0x0E, 0x03, 0x0E, 0x00, 0x00, 0x02, 0x25, 0x06, 0x04, 0x0E, 0x03, 0x0E, 0x00, 0x00,
    0x00, 0x54, 0x06, 0x00, 0x0E, 0x03, 0x06, 0x00, 0x00, 0x03, 0x83, 0x03, 0x0F, 0x00, 0x00, 0x02,
    0x3A, 0x03, 0x0E, 0x00, 0x00, 0x02, 0xA6, 0x06, 0x00, 0x0E, 0x15, 0x15, 0x14, 0x15, 0x17, 0x01,
    0x03, 0x16, 0x3B, 0x9A, 0xCA, 0x00, 0x03, 0x0D, 0x00, 0x00, 0x00, 0x0A, 0x03, 0x09, 0x00, 0x00,
    0x00, 0x30, 0x09, 0x15, 0x16, 0x07, 0x15, 0x03, 0x0E, 0x00, 0x00, 0x02, 0x76, 0x06, 0x07, 0x0E,
    0x03, 0x0E, 0x00, 0x00, 0x02, 0x76, 0x06, 0x17, 0x0E, 0x11, 0x00, 0x16, 0x0A, 0x03, 0x0E, 0x00,
    0x00, 0x02, 0x7F, 0x06, 0x0A, 0x0E, 0x15, 0x17, 0x00, 0x04, 0x07, 0x09, 0x07, 0x14, 0x07, 0x09,
    0x16, 0x0D, 0x16, 0x0A, 0x03, 0x0E, 0x00, 0x00, 0x02, 0x52, 0x06, 0x16, 0x0E, 0x03, 0x07, 0x00,
    0x00, 0x00, 0x0D, 0x14, 0x07, 0x03, 0x07, 0x00, 0x00, 0x00, 0x0A, 0x14, 0x07, 0x03, 0x0E, 0x00,
    0x00, 0x00, 0x54, 0x06, 0x00, 0x0E, 0x01, 0x07, 0x06, 0x0D, 0x07, 0x10, 0x07, 0x03, 0x0E, 0x00,
    0x00, 0x02, 0xB9, 0x06, 0x07, 0x0E, 0x06, 0x00, 0x0F, 0x14, 0x07, 0x12, 0x06, 0x03, 0x0E, 0x00,
    0x00, 0x02, 0xA6, 0x06, 0x00, 0x0E, 0x00, 0x00, 0x01, 0x75, 0x00, 0x00, 0x01, 0x72, 0x00, 0x00,
    0x01, 0x6B, 0x00, 0x00, 0x01, 0x74, 0x00, 0x00, 0x00, 0x2D, 0xFF, 0xFF, 0xFF, 0xF8, 0x00, 0x00,
    0x00, 0x08, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x01, 0x23, 0x23, 0x23, 0x23, 0x23, 0x23,
    0x23, 0x23, 0x23, 0x2E, 0x2E, 0x23, 0x2E, 0x2E, 0x4B, 0x23, 0x23, 0x2E, 0x2E, 0x23, 0x2E, 0x23,
    0x2E, 0x23, 0x23, 0x2E, 0x23, 0x2E, 0x2E, 0x23, 0x2E, 0x23, 0x23, 0x2E, 0x2E, 0x2E, 0x23, 0x23,
    0x2E, 0x23, 0x23, 0x23, 0x23, 0x2E, 0x23, 0x2E, 0x2E, 0x23, 0x23, 0x2E, 0x2E, 0x2E, 0x45, 0x2E,
    0x2E, 0x23, 0x23, 0x23, 0x23, 0x23, 0x23, 0x23, 0x23, 0x23, 0x56, 0x41, 0x55, 0x4C, 0x54, 0x20,
    0x52, 0x55, 0x4E, 0x0D, 0x0A, 0x41, 0x72, 0x72, 0x6F, 0x77, 0x73, 0x20, 0x6D, 0x6F, 0x76, 0x65,
    0x2E, 0x20, 0x52, 0x20, 0x72, 0x65, 0x73, 0x74, 0x61, 0x72, 0x74, 0x73, 0x2E, 0x20, 0x46, 0x69,
    0x6E, 0x64, 0x20, 0x4B, 0x2C, 0x20, 0x74, 0x68, 0x65, 0x6E, 0x20, 0x45, 0x2E, 0x0D, 0x0A, 0x00,
    0x4C, 0x6F, 0x63, 0x6B, 0x65, 0x64, 0x2E, 0x20, 0x46, 0x69, 0x6E, 0x64, 0x20, 0x4B, 0x2E, 0x0D,
    0x0A, 0x00, 0x4B, 0x65, 0x79, 0x20, 0x63, 0x6F, 0x6C, 0x6C, 0x65, 0x63, 0x74, 0x65, 0x64, 0x2E,
    0x0D, 0x0A, 0x00, 0x56, 0x61, 0x75, 0x6C, 0x74, 0x20, 0x6F, 0x70, 0x65, 0x6E, 0x21, 0x20, 0x4D,
    0x6F, 0x76, 0x65, 0x73, 0x3A, 0x20, 0x00, 0x00, 0x00, 0x00};



void setup() 
{
    Serial.begin(115200); 
    delay(2000);
    pinMode(CS_PIN_SRAM_00, OUTPUT);
    pinMode(CS_PIN_SRAM_01, OUTPUT);
    digitalWrite(CS_PIN_SRAM_00, HIGH); // Deselect chip initially
    digitalWrite(CS_PIN_SRAM_01, HIGH); // Deselect chip initially
    SPI.begin();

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

void writeProg()
{
    for(int i = 0; i < sizeof(prog); i++)
    {
        writeByte(i, prog[i]);
    }
}


enum { INSTR_CACHE_SIZE = 256 };

enum { REGS_SIZE = 24 };
uint32_t REGS[REGS_SIZE]; 

uint8_t INSTR_CACHE[INSTR_CACHE_SIZE];

uint32_t PC = 0;
uint32_t CACHE_BASE = 0;

void UPD_CACHE()
{
  PC = 0;

  for(uint16_t i = 0; i < INSTR_CACHE_SIZE; i++)
  {
    INSTR_CACHE[i] = readByte(CACHE_BASE + i);
  }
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
        uint32_t full_word = ((uint32_t)(readByte(REGS[a_reg])) << 24) | ((uint32_t)(readByte(REGS[a_reg] + 1)) << 16) | ((uint32_t)(readByte(REGS[a_reg] + 2)) << 8) | ((uint32_t)(readByte(REGS[a_reg] + 3))); 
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
        writeByte(REGS[a_reg], REGS[t_reg]>>24);
        writeByte(REGS[a_reg] + 1, REGS[t_reg]>>16);
        writeByte(REGS[a_reg] + 2, REGS[t_reg]>>8);
        writeByte(REGS[a_reg] + 3, REGS[t_reg]);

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

}

void loop() 
{
  Serial.print("\nSTARTING VM\n");
  PC = 0;
  for(int i = 0; i < sizeof(prog); i++)
  {
    writeByte(i, prog[i]);
  }
  execute_vm();
}

