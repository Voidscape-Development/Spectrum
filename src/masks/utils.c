#include "utils.h"

uint32_t next_power_of_2(uint32_t n)
{
	uint32_t power = 1;
	while (power < n) {
		power <<= 1;
	}
	return power;
}
