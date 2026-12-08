// Looking up a name's address: the question and the answer as they go over the network (RFC 1035).
// Pure C, unit-tested on the PC. core/sockets.c sends them.
#pragma once
#include <stddef.h>
#include <stdint.h>

// The question for host's IPv4 addresses. Its length, 0 if the name can't be one.
size_t dns_question(uint8_t* out, size_t cap, uint16_t id, const char* host);
// The addresses in an answer (as they're in memory: the first byte is the first number), and for how many
// seconds they're good. How many; 0: there are none; -1: this isn't the answer to that question.
int dns_answer(const uint8_t* msg, size_t n, uint16_t id, uint32_t* ips, int max, uint32_t* ttl);
