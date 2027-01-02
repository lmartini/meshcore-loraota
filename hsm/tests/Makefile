CXX ?= g++
CPPFLAGS += -I../core
CXXFLAGS ?= -O2 -g
CXXFLAGS += -std=c++11 -Wall -Wextra -Werror -pedantic
LDLIBS += -lcrypto
HEADERS := $(wildcard ../core/*.h) Crypto.h Simulation.h
SENDER := ../../examples/simple_sensor/lora_sender
.PHONY: all clean check parity sanitize portable
all: hsm-sim
hsm-sim: main.cpp $(HEADERS)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -UNDEBUG $< $(LDLIBS) -o $@
unit: unit.cpp $(HEADERS)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -UNDEBUG $< $(LDLIBS) -o $@
survey: survey.cpp $(HEADERS) ../radio/Ownership.h ../radio/Survey.h ../meshcore/Commands.h ../meshcore/Config.h
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -UNDEBUG -DHSM_MIN_CENTER_HZ=902250000UL -DHSM_MAX_CENTER_HZ=927750000UL $< -o $@
policy: policy.cpp ../core/Speed.h
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -UNDEBUG $< -o $@
reference: reference.cpp $(SENDER)/Protocol.cpp $(SENDER)/Sha256.cpp $(SENDER)/Protocol.h $(SENDER)/sha256/sha256.h
	$(CXX) $(CXXFLAGS) -UNDEBUG -DMESHCORE_LORA_OTA_SENDER -I$(SENDER) $(filter %.cpp,$^) -o $@
parity: reference policy
	./reference > sender.trace
	./policy > policy.trace
	diff -u sender.trace policy.trace
portable:
	@for header in ../core/*.h; do \
		echo "#include \"$$header\"" | $(CXX) $(CXXFLAGS) -fno-exceptions -fno-rtti -x c++ -fsyntax-only - || exit 1; \
	done
transfer: transfer.cpp $(HEADERS)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -UNDEBUG $< $(LDLIBS) -o $@
# Uses the same rweather/Crypto sources as the board, after the first PIO build.
BOARD_CRYPTO ?= ../../.pio/libdeps/RAK_4631_hsm_repeater/Crypto
CRYPTO_SRC := Crypto Hash SHA256 HKDF ChaCha ChaChaPoly Poly1305 Cipher AuthenticatedCipher
.PHONY: board-check file-check
file-check:
	PYTHONDONTWRITEBYTECODE=1 python3 companion_tcp.py
	$(MAKE) board-check CXXFLAGS="$(CXXFLAGS) -DHSM_FILE_SOURCE"
board-check: board.cpp onboard.h routing.h
	$(CXX) -I"$(BOARD_CRYPTO)" $(filter-out -pedantic,$(CXXFLAGS)) -UNDEBUG -DMESHCORE_ESP32_LORA_OTA -DMESHCORE_LORA_OTA_COMPANION $< \
		$(SENDER)/Protocol.cpp $(SENDER)/Sha256.cpp ../../examples/companion_radio/lora_ota/Sessions.cpp \
		../../src/helpers/esp32/lora_ota/Receiver.cpp $(foreach f,$(CRYPTO_SRC),"$(BOARD_CRYPTO)/$(f).cpp") -o board-test
	./board-test
check: hsm-sim unit survey transfer parity portable
	sh ../../tests/transfer_display/run.sh
	./transfer
	./unit
	./survey
	./hsm-sim --reverse --bytes 20001 --loss 2 --ack-loss 1 --lease 600 --seed 11
	./hsm-sim --mode 1 --fault ack --bytes 12345 --lease 180
	./hsm-sim --fault release --bytes 500 && exit 1 || test $$? -eq 1
	./hsm-sim --mode 2 >/dev/null 2>&1 && exit 1 || test $$? -eq 2
	PYTHONDONTWRITEBYTECODE=1 python3 ../../tests/lora_sender/run.py
sanitize:
	$(MAKE) clean
	$(MAKE) CXXFLAGS="-std=c++11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -no-pie" check
clean:
	rm -f hsm-sim unit survey transfer board-test policy reference sender.trace policy.trace
