# Makefile for Strada Digest libraries (Digest::MD5, Digest::SHA)
#
# Build: make
# Clean: make clean

STRADA = ../../strada
CC ?= gcc
TARGETS = MD5.o SHA.o

# One job per core, unless make is given -j itself (see the top Makefile)
BUILD_JOBS ?= $(shell nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 2)
ifeq ($(MAKELEVEL),0)
MAKEFLAGS += -j$(BUILD_JOBS)
endif
ifneq ($(filter clean rebuild,$(MAKECMDGOALS)),)
.NOTPARALLEL:
endif

.PHONY: all clean

all: $(TARGETS)

%.o: %.strada
	$(STRADA) -M $<
	@echo "Built: $@"

clean:
	rm -f $(TARGETS) *.so *.c
