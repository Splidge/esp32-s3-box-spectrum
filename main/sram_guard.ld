/* The capture hardware overwrites DRAM 0x3fcd0000-0x3fcdffff (IRAM alias 0x403c0000). */
ASSERT(_iram_end <= 0x403c0000, "RF capture bank overlaps IRAM")
ASSERT(_data_end <= 0x3fcd0000, "RF capture bank overlaps data")
ASSERT(_bss_end <= 0x3fcd0000, "RF capture bank overlaps BSS")
