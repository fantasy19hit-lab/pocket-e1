CC      ?= cc
CFLAGS  := -std=c11 -O2 -Wall -Wextra -Werror -DMC_HOST_SIM -Isrc
LDFLAGS := -lpthread -lm

CORE_SRCS := src/mc_ui.c src/mc_learn.c src/mc_pet.c src/mc_island.c \
             src/mc_bt.c src/mc_cloud.c src/mc_media.c src/mc_dsp.c \
             src/mc_storage.c src/mc_hw.c src/mc_ai.c

.PHONY: all assets test previews sim sfx voice arm64 clean

all: test

assets:
	python3 tools/gen_assets.py
	python3 tools/gen_pet_sprites.py
	python3 tools/gen_island_sprites.py
	python3 tools/gen_ai_avatar.py

sfx:
	python3 tools/gen_sfx.py

voice:
	python3 tools/gen_voice.py

test:
	@mkdir -p build/host
	$(CC) $(CFLAGS) tests/test_mc_core.c $(CORE_SRCS) $(LDFLAGS) -o build/host/test_mc_core
	$(CC) $(CFLAGS) tests/test_mc_pet.c src/mc_pet.c -lm -o build/host/test_mc_pet
	$(CC) $(CFLAGS) tests/test_mc_learn.c $(CORE_SRCS) $(LDFLAGS) -o build/host/test_mc_learn
	$(CC) $(CFLAGS) tests/test_mc_island.c src/mc_island.c -lm -o build/host/test_mc_island
	$(CC) $(CFLAGS) tests/test_mc_bt.c src/mc_bt.c $(LDFLAGS) -o build/host/test_mc_bt
	$(CC) $(CFLAGS) tests/test_mc_cloud.c src/mc_cloud.c $(LDFLAGS) -o build/host/test_mc_cloud
	./build/host/test_mc_core
	./build/host/test_mc_pet
	./build/host/test_mc_learn
	./build/host/test_mc_island
	./build/host/test_mc_bt
	./build/host/test_mc_cloud

previews:
	@mkdir -p build/host preview
	$(CC) $(CFLAGS) src/mc_main.c $(CORE_SRCS) $(LDFLAGS) -o build/host/pocket-e1-sim
	./build/host/pocket-e1-sim --render-previews preview

UNAME_S := $(shell uname -s)
ifeq ($(UNAME_S),Darwin)
  SIM_LIB := build/libe1_sim.dylib
else
  SIM_LIB := build/libe1_sim.so
endif

sim:
	@mkdir -p build
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -DMC_HOST_SIM -shared -fPIC -Isrc \
	  src/mc_sim_lib.c $(CORE_SRCS) $(LDFLAGS) -o $(SIM_LIB)
	@echo "[+] Built browser simulator shared library -> $(SIM_LIB)"
	@echo "[+] Run: python3 web_sim/server.py"

arm64:
	bash deploy/build_e1.sh

clean:
	rm -rf build preview
