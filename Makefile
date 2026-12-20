.PHONY: setup build menuconfig clean

setup:
	./tools/setup.sh

build:
	./tools/idf.sh build

menuconfig:
	./tools/idf.sh menuconfig

clean:
	./tools/idf.sh fullclean

.PHONY: dual-can-build
dual-can-build: build

.PHONY: check lint lint-policy test format format-check flash monitor

.PHONY: test-host
test-host: test-dhcp test-recovery test-mdns test-buses test-identity test-apps

check: test-host
	./tools/quality.sh check

.PHONY: test-recovery
test-recovery:
	mkdir -p build/ws-qa
	$(CXX) -std=c++20 -Wall -Wextra -Werror -Icomponents/host_link \
	    tools/test_recovery.cpp -o build/ws-qa/test_recovery
	build/ws-qa/test_recovery

.PHONY: test-mdns
test-mdns:
	mkdir -p build/mdns-qa
	$(CXX) -std=c++20 -Wall -Wextra -Werror -Itools/stubs -Icomponents/command_service -Icomponents/host_link \
	    $(foreach component,host_link can_core cmd_core isotp_core config_core,-Icomponents/$(component)/include) \
	    tools/test_mdns.cpp components/host_link/hostname.cpp components/host_link/access_point.cpp \
	    components/command_service/wireless_commands.cpp components/host_link/remote_settings.cpp $(HOST_CMD_SOURCES) -o build/mdns-qa/test_mdns
	build/mdns-qa/test_mdns
	build/mdns-qa/test_mdns restored
	build/mdns-qa/test_mdns corrupt

.PHONY: test-dhcp
test-dhcp:
	mkdir -p build/dhcp-qa
	$(CC) -std=c11 -Wall -Wextra -Werror -Icomponents/host_link \
	    tools/test_ap_dhcp.c -o build/dhcp-qa/test_ap_dhcp
	build/dhcp-qa/test_ap_dhcp

lint:
	./tools/quality.sh lint

lint-policy:
	./tools/quality.sh policy

# Preserve the hardware test entry point in a checkout with the optional bench suite.
ifneq ($(wildcard integration_tests/hardware.sh),)
test: integration-hardware

.PHONY: integration-setup integration-test integration-collect integration-hardware
integration-setup:
	cd integration_tests && uv sync --frozen

integration-test: integration-hardware

integration-collect:
	./integration_tests/run.sh --collect-only -q $(ARGS)

integration-hardware:
	./integration_tests/hardware.sh $(ARGS)

.PHONY: integration-check integration-lint
integration-check:
	./integration_tests/check.sh

integration-lint:
	./integration_tests/lint.sh
else
test: test-host
endif

format:
	./tools/quality.sh format

format-check:
	./tools/quality.sh format-check

flash:
	@test -n "$(PORT)" || { echo 'Usage: make flash PORT=/dev/cu.usbmodem…'; exit 1; }
	./tools/idf.sh -p "$(PORT)" flash

monitor:
	@test -n "$(PORT)" || { echo 'Usage: make monitor PORT=/dev/cu.usbmodem…'; exit 1; }
	./tools/idf.sh -p "$(PORT)" monitor

.PHONY: test-apps test-web
test-apps:
	mkdir -p build/ws-qa
	$(CXX) -std=c++20 -Wall -Wextra -Werror -Itools/stubs -Icomponents/command_service \
	    $(foreach component,can_core cmd_core isotp_core config_core config_nvs,-Icomponents/$(component)/include) \
	    tools/test_apps.cpp components/command_service/app_settings.cpp components/config_core/text.cpp \
	    components/config_nvs/app_list.cpp components/config_nvs/settings_namespace.cpp \
	    $(HOST_CMD_SOURCES) components/cmd_core/hex_line.cpp components/cmd_core/frame_text.cpp \
	    -o build/ws-qa/test_apps
	build/ws-qa/test_apps

test-web: test-apps
	mkdir -p build/ws-qa
	$(CXX) -std=c++20 -Wall -Wextra -Werror -Icomponents/host_link \
	    tools/test_ws_reply.cpp -o build/ws-qa/test_ws_reply
	build/ws-qa/test_ws_reply
	$(CXX) -std=c++20 -Wall -Wextra -Werror -Icomponents/host_link -Icomponents/config_nvs/include \
	    tools/test_launcher.cpp -o build/ws-qa/test_launcher
	npm install --prefix build/ws-qa --no-save --no-package-lock --no-audit --no-fund playwright@1.66.0 ws@8.23.3
	NODE_PATH="$(CURDIR)/build/ws-qa/node_modules" node tools/test_web.cjs

HOST_CMD_SOURCES = $(foreach src,replies checked_text filter flow_pairs periodic transmit j1939_filter j1939_filter_context j1939_pgn,components/cmd_core/$(src).cpp)

.PHONY: test-buses
test-buses:
	mkdir -p build/bus-qa
	$(CXX) -std=c++20 -Wall -Wextra -Werror -Imain -Itools/stubs \
	    $(foreach component,can_core bus_manager lin_core cmd_core isotp_core config_core lin_runtime can_twai lin_rmt lin_commands,-Icomponents/$(component)/include) \
	    -Icomponents/lin_rmt -Icomponents/lin_commands \
	    -Icomponents/command_service components/command_service/bus_commands.cpp \
	    components/bus_manager/manager.cpp $(HOST_CMD_SOURCES) \
	    tools/test_buses.cpp main/hardware.cpp main/profile.cpp components/bus_manager/can_session.cpp \
	    components/lin_core/frame.cpp components/lin_commands/parse_frame.cpp \
	    components/lin_rmt/pulse_encoder.cpp components/lin_rmt/pulse_decoder.cpp \
	    -o build/bus-qa/test_buses
	build/bus-qa/test_buses
	build/bus-qa/test_buses corrupt
	build/bus-qa/test_buses mixed
	build/bus-qa/test_buses lin
	build/bus-qa/test_buses led

.PHONY: test-identity
test-identity:
	mkdir -p build/identity-qa
	$(CXX) -std=c++20 -Wall -Wextra -Werror -Itools/stubs \
	    $(foreach component,can_core cmd_core isotp_core config_core config_nvs,-Icomponents/$(component)/include) \
	    -Icomponents/command_service -Icomponents/cmd_core tools/test_identity.cpp \
	    components/config_core/identifier.cpp components/config_core/identity.cpp components/config_core/text.cpp \
	    components/config_nvs/nvs_store.cpp components/config_nvs/user_byte.cpp components/config_nvs/settings_namespace.cpp \
	    components/command_service/identity_settings.cpp $(HOST_CMD_SOURCES) \
	    components/cmd_core/identity_queries.cpp components/cmd_core/identity_commands.cpp \
	    components/cmd_core/hex_line.cpp components/cmd_core/frame_text.cpp \
	    -o build/identity-qa/test_identity
	build/identity-qa/test_identity
	build/identity-qa/test_identity previous
	build/identity-qa/test_identity current
	build/identity-qa/test_identity ambiguous

.PHONY: remote remote-tunnel test-remote
build/remote/node_modules/ws/package.json:
	npm install --prefix build/remote --no-save --no-package-lock --no-audit --no-fund ws@8.23.3

remote remote-tunnel: build/remote/node_modules/ws/package.json
	NODE_PATH="$(CURDIR)/build/remote/node_modules" node tools/remote.cjs $(if $(filter remote-tunnel,$@),--tunnel)

test-remote: build/remote/node_modules/ws/package.json
	NODE_PATH="$(CURDIR)/build/remote/node_modules" node --test tools/test_remote.cjs
