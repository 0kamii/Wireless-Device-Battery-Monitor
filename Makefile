# Builds BatteryHub.exe with MinGW-w64 (MSYS2 MINGW64/UCRT64 shell, or any mingw g++ on PATH).
CXX      ?= g++
WINDRES  ?= windres
VERSION  ?= 0.0.0
CHANNEL  ?= dev
.DEFAULT_GOAL := BatteryHub.exe
CXXFLAGS ?= -std=c++17 -Os -Wall -Wno-missing-field-initializers -ffunction-sections -fdata-sections \
            -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00
LDFLAGS  ?= -municode -mwindows -static -s -Wl,--gc-sections
LIBS     := -lhid -lsetupapi -lcfgmgr32 -lole32 -loleaut32 -lcomctl32 -lgdi32 -lruntimeobject -lws2_32 -lwinhttp -lbcrypt -lversion -lbluetoothapis -ld3d11 -ldxgi -ld2d1 -ldcomp -ldwmapi

SRC := $(wildcard src/*.cpp) $(wildcard src/drivers/*.cpp)
OBJ := $(patsubst src/%.cpp,build/%.o,$(SRC)) build/app_res.o

BatteryHub.exe: $(OBJ)
	$(CXX) $(LDFLAGS) $^ -o $@ $(LIBS)

build/%.o: src/%.cpp $(wildcard src/*.h src/drivers/*.h native/*.h) build/version.h
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -municode -c $< -o $@

build/version.h: scripts/generate-version.ps1 FORCE
	powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts/generate-version.ps1 -Version "$(VERSION)" -Channel "$(CHANNEL)"

# Every lang/*.txt is a built-in UI language: joined into one resource, each after an "@file <name>" line.
build/languages.txt: $(wildcard lang/*.txt)
	@mkdir -p build
	@printf '' > $@; for f in $^; do printf '@file %s\n' "$$(basename $$f .txt)" >> $@; cat "$$f" >> $@; printf '\n' >> $@; done

build/app_res.o: res/app.rc res/app.manifest res/app.ico res/app_light.ico res/kris.jpg build/languages.txt build/version.h
	@mkdir -p build
	$(WINDRES) -i $< -o $@ --include-dir res --include-dir build

clean:
	rm -rf build BatteryHub.exe

test: test-registered test-update-core test-update-win test-update-signature
	@mkdir -p build
	$(CXX) -std=c++17 -O2 -Wall tests/device_aliases_test.cpp -o build/device_aliases_test.exe
	./build/device_aliases_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/alert_rules_test.cpp -o build/alert_rules_test.exe
	./build/alert_rules_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/greeting_rules_test.cpp -o build/greeting_rules_test.exe
	./build/greeting_rules_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/refresh_policy_test.cpp -o build/refresh_policy_test.exe
	./build/refresh_policy_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/history_model_test.cpp -o build/history_model_test.exe
	./build/history_model_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/runtime_estimate_test.cpp -o build/runtime_estimate_test.exe
	./build/runtime_estimate_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/charge_estimate_test.cpp -o build/charge_estimate_test.exe
	./build/charge_estimate_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/voltage_charge_test.cpp -o build/voltage_charge_test.exe
	./build/voltage_charge_test.exe
	$(CXX) $(CXXFLAGS) tests/status_json_test.cpp src/status_json.cpp -o build/status_json_test.exe
	./build/status_json_test.exe
	$(CXX) -std=c++17 -O2 -Wall tests/armorx_trend_test.cpp -o build/armorx_trend_test.exe
	./build/armorx_trend_test.exe
	$(CXX) -std=c++17 -O2 -Wall tests/kysona_hide_test.cpp -o build/kysona_hide_test.exe
	./build/kysona_hide_test.exe
	$(CXX) $(CXXFLAGS) tests/hecate_g5m_pro_test.cpp src/drivers/hecate_g5m_pro.cpp -o build/hecate_g5m_pro_test.exe
	./build/hecate_g5m_pro_test.exe
	$(CXX) $(CXXFLAGS) tests/headset_chips_test.cpp src/drivers/headset_chips.cpp -o build/headset_chips_test.exe
	./build/headset_chips_test.exe
	$(CXX) $(CXXFLAGS) tests/launcher_reader_test.cpp src/drivers/darmoshark.cpp -o build/launcher_reader_test.exe
	./build/launcher_reader_test.exe
	$(CXX) $(CXXFLAGS) tests/cbmouse_reader_test.cpp src/drivers/aula.cpp -o build/cbmouse_reader_test.exe
	./build/cbmouse_reader_test.exe
	$(CXX) $(CXXFLAGS) tests/holtek_reader_test.cpp src/drivers/atk_bitmouse.cpp -o build/holtek_reader_test.exe
	./build/holtek_reader_test.exe
	$(CXX) $(CXXFLAGS) tests/atk_zero_driver_test.cpp src/drivers/atk_bitmouse.cpp -o build/atk_zero_driver_test.exe
	./build/atk_zero_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/atk_keyboard_driver_test.cpp src/drivers/atk_keyboard.cpp -o build/atk_keyboard_driver_test.exe
	./build/atk_keyboard_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/autodetect_test.cpp src/drivers/autodetect.cpp -o build/autodetect_test.exe
	./build/autodetect_test.exe
	$(CXX) -std=c++17 -O2 -Wall tests/kysona_not_compx_test.cpp -o build/kysona_not_compx_test.exe
	./build/kysona_not_compx_test.exe
	$(CXX) $(CXXFLAGS) tests/kysona_fb40_test.cpp src/drivers/kysona.cpp -o build/kysona_fb40_test.exe
	./build/kysona_fb40_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/receiver_frames_test.cpp -o build/receiver_frames_test.exe
	./build/receiver_frames_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Isrc tests/airpods_protocol_test.cpp -o build/airpods_protocol_test.exe
	./build/airpods_protocol_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/reading_freshness_test.cpp -o build/reading_freshness_test.exe
	./build/reading_freshness_test.exe
	$(CXX) $(CXXFLAGS) tests/battery_state_test.cpp -o build/battery_state_test.exe
	./build/battery_state_test.exe
	$(CXX) $(CXXFLAGS) tests/hid_inventory_test.cpp -o build/hid_inventory_test.exe
	./build/hid_inventory_test.exe
	$(CXX) $(CXXFLAGS) tests/logitech_idle_test.cpp -o build/logitech_idle_test.exe
	./build/logitech_idle_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/controller_idle_test.cpp -o build/controller_idle_test.exe
	./build/controller_idle_test.exe
	$(CXX) -std=c++17 -O2 -Wall tests/myfinder_layout_test.cpp -o build/myfinder_layout_test.exe
	./build/myfinder_layout_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/strip_place_test.cpp -o build/strip_place_test.exe
	./build/strip_place_test.exe
	$(CXX) $(CXXFLAGS) -static tests/composition_hit_test.cpp -o build/composition_hit_test.exe $(LIBS)
	./build/composition_hit_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/demo_history_test.cpp -o build/demo_history_test.exe
	./build/demo_history_test.exe
	$(CXX) $(CXXFLAGS) tests/aula_mouse_driver_test.cpp src/drivers/aula_mouse.cpp -o build/aula_mouse_driver_test.exe
	./build/aula_mouse_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/aula_headset_driver_test.cpp src/drivers/aula_headset.cpp -o build/aula_headset_driver_test.exe
	./build/aula_headset_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/darkrim_driver_test.cpp src/drivers/darkrim.cpp -o build/darkrim_driver_test.exe
	./build/darkrim_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/rog_omni_driver_test.cpp src/drivers/rog.cpp -o build/rog_omni_driver_test.exe
	./build/rog_omni_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/nuphy_driver_test.cpp src/drivers/nuphy.cpp -o build/nuphy_driver_test.exe
	./build/nuphy_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/ichip_keyboard_driver_test.cpp src/drivers/ichip_keyboard.cpp -o build/ichip_keyboard_driver_test.exe
	./build/ichip_keyboard_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/nuphy_protocol_test.cpp -o build/nuphy_protocol_test.exe
	./build/nuphy_protocol_test.exe
	$(CXX) $(CXXFLAGS) tests/nuphy_battery_firmware_test.cpp src/drivers/nuphy_halo96.cpp -o build/nuphy_battery_firmware_test.exe
	./build/nuphy_battery_firmware_test.exe
	$(CXX) $(CXXFLAGS) tests/maono_driver_test.cpp src/drivers/maono.cpp -o build/maono_driver_test.exe
	./build/maono_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/sonix_driver_test.cpp src/drivers/sonix.cpp -o build/sonix_driver_test.exe
	./build/sonix_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/waizowl_ogm_driver_test.cpp src/drivers/darmoshark.cpp -o build/waizowl_ogm_driver_test.exe
	./build/waizowl_ogm_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/playstation_driver_test.cpp src/drivers/playstation.cpp -o build/playstation_driver_test.exe
	./build/playstation_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/hub_5565_headsets_test.cpp src/drivers/hub_5565_headsets.cpp -o build/hub_5565_headsets_test.exe
	./build/hub_5565_headsets_test.exe
	$(CXX) $(CXXFLAGS) tests/astro_driver_test.cpp src/drivers/astro.cpp -o build/astro_driver_test.exe
	./build/astro_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/corsair_bragi_driver_test.cpp src/drivers/corsair.cpp -o build/corsair_bragi_driver_test.exe
	./build/corsair_bragi_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/steelseries_mouse_test.cpp src/drivers/steelseries.cpp -o build/steelseries_mouse_test.exe
	./build/steelseries_mouse_test.exe
	$(CXX) $(CXXFLAGS) tests/steelseries_driver_test.cpp src/drivers/steelseries.cpp -o build/steelseries_driver_test.exe
	./build/steelseries_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/pulsar_feinmann_test.cpp src/drivers/pulsar.cpp -o build/pulsar_feinmann_test.exe
	./build/pulsar_feinmann_test.exe
	$(CXX) $(CXXFLAGS) tests/razer_barracuda_chroma_test.cpp src/drivers/razer_headset.cpp -o build/razer_barracuda_chroma_test.exe
	./build/razer_barracuda_chroma_test.exe
	$(CXX) $(CXXFLAGS) tests/razer_nari_test.cpp src/drivers/razer_headset.cpp -o build/razer_nari_test.exe
	./build/razer_nari_test.exe
	$(CXX) $(CXXFLAGS) tests/razer_barracuda_x_test.cpp src/drivers/razer_headset.cpp -o build/razer_barracuda_x_test.exe
	./build/razer_barracuda_x_test.exe
	$(CXX) $(CXXFLAGS) tests/razer_connection_test.cpp src/drivers/razer.cpp -o build/razer_connection_test.exe
	./build/razer_connection_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/bt_session_gate_test.cpp -o build/bt_session_gate_test.exe
	./build/bt_session_gate_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/huawei_freebuds_protocol_test.cpp -o build/huawei_freebuds_protocol_test.exe
	./build/huawei_freebuds_protocol_test.exe
	$(CXX) -std=c++17 -O2 -Wall tests/rapoo_protocol_test.cpp -o build/rapoo_protocol_test.exe
	./build/rapoo_protocol_test.exe
	$(CXX) -std=c++17 -O2 -Wall tests/sony_inzone_protocol_test.cpp -o build/sony_inzone_protocol_test.exe
	./build/sony_inzone_protocol_test.exe
	$(CXX) $(CXXFLAGS) tests/rapoo_driver_test.cpp src/drivers/rapoo.cpp -o build/rapoo_driver_test.exe
	./build/rapoo_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/solakaka_driver_test.cpp src/drivers/solakaka.cpp -o build/solakaka_driver_test.exe
	./build/solakaka_driver_test.exe
	$(CXX) -std=c++17 -O2 -Wall tests/rawm_protocol_test.cpp -o build/rawm_protocol_test.exe
	./build/rawm_protocol_test.exe
	$(CXX) $(CXXFLAGS) tests/rawm_driver_test.cpp src/drivers/rawm.cpp -o build/rawm_driver_test.exe
	./build/rawm_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/ninjutso_driver_test.cpp src/drivers/ninjutso.cpp -o build/ninjutso_driver_test.exe
	./build/ninjutso_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/dareu_driver_test.cpp src/drivers/dareu.cpp -o build/dareu_driver_test.exe
	./build/dareu_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/requested_devices_test.cpp src/drivers/known_receivers.cpp src/drivers/gamebooster.cpp src/drivers/scyrox.cpp src/drivers/mchose_headset.cpp src/drivers/mchose_v9pro.cpp src/drivers/dareu.cpp src/drivers/rapoo.cpp src/drivers/gamesir.cpp src/drivers/mchose_g3.cpp src/drivers/semico.cpp src/drivers/kysona.cpp src/drivers/atk_bitmouse.cpp src/drivers/lamzu.cpp src/drivers/darmoshark.cpp src/drivers/pressplay_icarus.cpp src/drivers/raigor.cpp src/drivers/machenike.cpp src/drivers/sinowealth_receiver.cpp src/drivers/endorfy.cpp src/drivers/hecate_mojhon.cpp src/drivers/misc_mice.cpp src/drivers/xenta_protocol.cpp src/drivers/sonix.cpp src/drivers/cherry.cpp src/drivers/roccat.cpp src/drivers/turtlebeach.cpp src/drivers/glorious.cpp src/drivers/ml903_nearlink.cpp src/drivers/headset_chips.cpp src/drivers/zhuaudio.cpp src/drivers/eweadn.cpp src/drivers/razer_headset.cpp src/drivers/hyperx.cpp src/drivers/mchose_keyboard.cpp -o build/requested_devices_test.exe
	./build/requested_devices_test.exe
	$(CXX) $(CXXFLAGS) tests/raigor_driver_test.cpp src/drivers/raigor.cpp -o build/raigor_driver_test.exe
	./build/raigor_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/cherry_driver_test.cpp src/drivers/cherry.cpp -o build/cherry_driver_test.exe
	./build/cherry_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/cherry_xtrfy_driver_test.cpp src/drivers/cherry.cpp -o build/cherry_xtrfy_driver_test.exe
	./build/cherry_xtrfy_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/ninjutso_cable_test.cpp src/drivers/ninjutso.cpp -o build/ninjutso_cable_test.exe
	./build/ninjutso_cable_test.exe
	$(CXX) $(CXXFLAGS) tests/machenike_driver_test.cpp src/drivers/machenike.cpp -o build/machenike_driver_test.exe
	./build/machenike_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/niceboy_driver_test.cpp src/drivers/niceboy.cpp -o build/niceboy_driver_test.exe
	./build/niceboy_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/beitong_driver_test.cpp src/drivers/beitong.cpp -o build/beitong_driver_test.exe
	./build/beitong_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/gamebooster_driver_test.cpp src/drivers/gamebooster.cpp -o build/gamebooster_driver_test.exe
	./build/gamebooster_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/redragon_evision_driver_test.cpp src/drivers/redragon_evision.cpp -o build/redragon_evision_driver_test.exe
	./build/redragon_evision_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/alienware_driver_test.cpp src/drivers/alienware.cpp -o build/alienware_driver_test.exe
	./build/alienware_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/audeze_driver_test.cpp src/drivers/audeze.cpp -o build/audeze_driver_test.exe
	./build/audeze_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/audeze_retry_test.cpp -o build/audeze_retry_test.exe
	./build/audeze_retry_test.exe
	$(CXX) $(CXXFLAGS) tests/roccat_driver_test.cpp src/drivers/roccat.cpp -o build/roccat_driver_test.exe
	./build/roccat_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/mchose_modern_driver_test.cpp src/drivers/mchose_modern.cpp -o build/mchose_modern_driver_test.exe
	./build/mchose_modern_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/xiaomi_driver_test.cpp src/drivers/xiaomi.cpp -o build/xiaomi_driver_test.exe
	./build/xiaomi_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/mchose_v9pro_driver_test.cpp src/drivers/mchose_v9pro.cpp -o build/mchose_v9pro_driver_test.exe
	./build/mchose_v9pro_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/mchose_v9turbo_driver_test.cpp src/drivers/mchose_v9turbo.cpp -o build/mchose_v9turbo_driver_test.exe
	./build/mchose_v9turbo_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/xiberia_driver_test.cpp src/drivers/xiberia.cpp -o build/xiberia_driver_test.exe
	./build/xiberia_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/pwnage_driver_test.cpp src/drivers/pwnage.cpp -o build/pwnage_driver_test.exe
	./build/pwnage_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/mchose_driver_test.cpp src/drivers/mchose.cpp -o build/mchose_driver_test.exe
	./build/mchose_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/wlmouse_driver_test.cpp src/drivers/wlmouse.cpp -o build/wlmouse_driver_test.exe
	./build/wlmouse_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/arbiter_driver_test.cpp src/drivers/arbiter.cpp src/drivers/lamzu.cpp -o build/arbiter_driver_test.exe
	./build/arbiter_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/mchose_keyboard_driver_test.cpp src/drivers/mchose_keyboard.cpp -o build/mchose_keyboard_driver_test.exe
	./build/mchose_keyboard_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/ajazz_aj139_driver_test.cpp src/drivers/misc_mice.cpp src/drivers/xenta_protocol.cpp -o build/ajazz_aj139_driver_test.exe
	./build/ajazz_aj139_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/pressplay_icarus_test.cpp src/drivers/pressplay_icarus.cpp -o build/pressplay_icarus_test.exe
	./build/pressplay_icarus_test.exe
	$(CXX) $(CXXFLAGS) tests/vgn_driver_test.cpp src/drivers/vgn.cpp -o build/vgn_driver_test.exe
	./build/vgn_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/vgn_client_test.cpp src/drivers/vgn_client.cpp src/drivers/vgn_protocol.cpp -o build/vgn_client_test.exe
	./build/vgn_client_test.exe
	$(CXX) $(CXXFLAGS) tests/vgn_protocol_test.cpp src/drivers/vgn_protocol.cpp -o build/vgn_protocol_test.exe
	./build/vgn_protocol_test.exe
	$(CXX) $(CXXFLAGS) tests/beiying_driver_test.cpp src/drivers/eweadn.cpp -o build/beiying_driver_test.exe
	./build/beiying_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/vaxee_driver_test.cpp src/drivers/vaxee.cpp -o build/vaxee_driver_test.exe
	./build/vaxee_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/eightbitdo_keyboard_driver_test.cpp src/drivers/eightbitdo.cpp -o build/eightbitdo_keyboard_driver_test.exe
	./build/eightbitdo_keyboard_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/nzxt_driver_test.cpp src/drivers/nzxt.cpp -o build/nzxt_driver_test.exe
	./build/nzxt_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/akg_driver_test.cpp src/drivers/akg.cpp -o build/akg_driver_test.exe
	./build/akg_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/eightbitdo_driver_test.cpp src/drivers/eightbitdo.cpp -o build/eightbitdo_driver_test.exe
	./build/eightbitdo_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/finalmouse_driver_test.cpp src/drivers/finalmouse.cpp -o build/finalmouse_driver_test.exe
	./build/finalmouse_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/endgame_driver_test.cpp src/drivers/endgame.cpp -o build/endgame_driver_test.exe
	./build/endgame_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/keychron_driver_test.cpp src/drivers/keychron.cpp -o build/keychron_driver_test.exe
	./build/keychron_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/hyperx_haste_driver_test.cpp src/drivers/hyperx.cpp -o build/hyperx_haste_driver_test.exe
	./build/hyperx_haste_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/hyperx_dart_driver_test.cpp src/drivers/hyperx.cpp -o build/hyperx_dart_driver_test.exe
	./build/hyperx_dart_driver_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Isrc tests/jbl_speaker_protocol_test.cpp -o build/jbl_speaker_protocol_test.exe
	./build/jbl_speaker_protocol_test.exe
	$(CXX) -std=c++17 -O2 -Wall tests/ikf_protocol_test.cpp -o build/ikf_protocol_test.exe
	./build/ikf_protocol_test.exe
	$(CXX) $(CXXFLAGS) tests/ikf_driver_test.cpp src/drivers/ikf.cpp -o build/ikf_driver_test.exe
	./build/ikf_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/jbl_quantum810_driver_test.cpp src/drivers/jbl.cpp -o build/jbl_quantum810_driver_test.exe
	./build/jbl_quantum810_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/hyperx_cloud_flight_s_driver_test.cpp src/drivers/hyperx.cpp -o build/hyperx_cloud_flight_s_driver_test.exe
	./build/hyperx_cloud_flight_s_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/aula_sc580_test.cpp src/drivers/aula.cpp -o build/aula_sc580_test.exe
	./build/aula_sc580_test.exe
	$(CXX) $(CXXFLAGS) tests/aula_f99max_driver_test.cpp src/drivers/ajazz_aula_receivers.cpp -o build/aula_f99max_driver_test.exe
	./build/aula_f99max_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/hyperx_stinger_driver_test.cpp src/drivers/hyperx.cpp -o build/hyperx_stinger_driver_test.exe
	./build/hyperx_stinger_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/hyperx_stinger2_driver_test.cpp src/drivers/hyperx.cpp -o build/hyperx_stinger2_driver_test.exe
	./build/hyperx_stinger2_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/rongyuan_driver_test.cpp src/drivers/rongyuan.cpp -o build/rongyuan_driver_test.exe
	./build/rongyuan_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/semico_driver_test.cpp src/drivers/semico.cpp -o build/semico_driver_test.exe
	./build/semico_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/sinowealth_receiver_test.cpp src/drivers/sinowealth_receiver.cpp -o build/sinowealth_receiver_test.exe
	./build/sinowealth_receiver_test.exe
	$(CXX) -std=c++17 -O2 -Wall tests/galaxy_buds_protocol_test.cpp -o build/galaxy_buds_protocol_test.exe
	./build/galaxy_buds_protocol_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/nothing_ear_protocol_test.cpp -o build/nothing_ear_protocol_test.exe
	./build/nothing_ear_protocol_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/phonelink_protocol_test.cpp -o build/phonelink_protocol_test.exe
	./build/phonelink_protocol_test.exe
	$(CXX) -std=c++17 -O2 -Wall tests/sony_headphones_protocol_test.cpp -o build/sony_headphones_protocol_test.exe
	./build/sony_headphones_protocol_test.exe
	$(CXX) -std=c++17 -O2 -Wall tests/soundcore_protocol_test.cpp -o build/soundcore_protocol_test.exe
	./build/soundcore_protocol_test.exe
	$(CXX) -std=c++17 -O2 -Wall tests/logitech_g435_0adf_test.cpp -o build/logitech_g435_0adf_test.exe
	./build/logitech_g435_0adf_test.exe
	$(CXX) $(CXXFLAGS) tests/logitech_c534_wake_test.cpp src/drivers/logitech.cpp -o build/logitech_c534_wake_test.exe
	./build/logitech_c534_wake_test.exe
	$(CXX) -std=c++17 -O2 -Wall tests/logitech_g435_0acb_driver_test.cpp -o build/logitech_g435_0acb_driver_test.exe -lole32
	./build/logitech_g435_0acb_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/logitech_g735_driver_test.cpp src/drivers/logitech_g735.cpp -o build/logitech_g735_driver_test.exe
	./build/logitech_g735_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/logitech_centurion_driver_test.cpp src/drivers/logitech_centurion.cpp -o build/logitech_centurion_driver_test.exe
	./build/logitech_centurion_driver_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Isrc tests/xenta_protocol_test.cpp src/drivers/xenta_protocol.cpp -o build/xenta_protocol_test.exe
	./build/xenta_protocol_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/coarse_level_test.cpp -o build/coarse_level_test.exe
	./build/coarse_level_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/battery_sanity_test.cpp -o build/battery_sanity_test.exe
	./build/battery_sanity_test.exe
	$(CXX) $(CXXFLAGS) tests/playstation_ds4_usb_test.cpp src/drivers/playstation.cpp -o build/playstation_ds4_usb_test.exe
	./build/playstation_ds4_usb_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/incott_protocol_test.cpp -o build/incott_protocol_test.exe
	./build/incott_protocol_test.exe
	$(CXX) $(CXXFLAGS) -Isrc tests/incott_driver_test.cpp src/drivers/misc_mice.cpp src/drivers/xenta_protocol.cpp -o build/incott_driver_test.exe
	./build/incott_driver_test.exe
	$(CXX) -std=c++17 -O2 -Wall tests/labels_test.cpp src/labels.cpp -o build/labels_test.exe
	./build/labels_test.exe
	$(CXX) $(CXXFLAGS) tests/brands_test.cpp src/brands.cpp -o build/brands_test.exe
	./build/brands_test.exe
	$(CXX) $(CXXFLAGS) tests/hid_events_test.cpp src/drivers/event_decoders.cpp src/drivers/logitech_events.cpp -o build/hid_events_test.exe
	./build/hid_events_test.exe
	$(CXX) -std=c++17 -O2 -Wall tests/g435_estimate_test.cpp -o build/g435_estimate_test.exe
	./build/g435_estimate_test.exe
	$(CXX) -std=c++17 -O2 -Wall tests/battery_intelligence_test.cpp src/battery_intelligence.cpp src/i18n.cpp -o build/battery_intelligence_test.exe
	./build/battery_intelligence_test.exe
	$(CXX) -std=c++17 -O2 -Wall tests/dashboard_model_test.cpp src/battery_intelligence.cpp src/i18n.cpp -o build/dashboard_model_test.exe
	./build/dashboard_model_test.exe
	$(CXX) -std=c++17 -O2 -Wall tests/multi_battery_test.cpp -o build/multi_battery_test.exe
	./build/multi_battery_test.exe
	$(CXX) -std=c++17 -O2 -Wall tests/xbox_bluetooth_identity_test.cpp -o build/xbox_bluetooth_identity_test.exe
	./build/xbox_bluetooth_identity_test.exe
	$(CXX) $(CXXFLAGS) tests/jabra_driver_test.cpp src/drivers/jabra.cpp -o build/jabra_driver_test.exe
	./build/jabra_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/pulsar_driver_test.cpp src/drivers/pulsar.cpp -o build/pulsar_driver_test.exe
	./build/pulsar_driver_test.exe
	$(CXX) -std=c++17 -O2 -Wall tests/gamesir_ble_protocol_test.cpp -o build/gamesir_ble_protocol_test.exe
	./build/gamesir_ble_protocol_test.exe
	$(CXX) $(CXXFLAGS) tests/gamesir_driver_test.cpp src/drivers/gamesir.cpp -o build/gamesir_driver_test.exe
	./build/gamesir_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/gamesir_sapjoy_driver_test.cpp src/drivers/gamesir_sapjoy.cpp src/drivers/gamesir_sapjoy_protocol.cpp -o build/gamesir_sapjoy_driver_test.exe
	./build/gamesir_sapjoy_driver_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/gamesir_sapjoy_protocol_test.cpp src/drivers/gamesir_sapjoy_protocol.cpp -o build/gamesir_sapjoy_protocol_test.exe
	./build/gamesir_sapjoy_protocol_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/fastpair_stream_test.cpp -o build/fastpair_stream_test.exe
	./build/fastpair_stream_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/hotkey_model_test.cpp -o build/hotkey_model_test.exe
	./build/hotkey_model_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/headset_settings_test.cpp -o build/headset_settings_test.exe
	./build/headset_settings_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/app_volume_test.cpp -o build/app_volume_test.exe
	./build/app_volume_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/roccat_xp_air_test.cpp -o build/roccat_xp_air_test.exe
	./build/roccat_xp_air_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/glorious_model_i2_test.cpp -o build/glorious_model_i2_test.exe
	./build/glorious_model_i2_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/bloody_protocol_test.cpp -o build/bloody_protocol_test.exe
	./build/bloody_protocol_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/scuf_protocol_test.cpp -o build/scuf_protocol_test.exe
	./build/scuf_protocol_test.exe
	$(CXX) $(CXXFLAGS) tests/bloody_driver_test.cpp src/drivers/bloody.cpp -o build/bloody_driver_test.exe
	./build/bloody_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/akko_keyboard_driver_test.cpp src/drivers/akko_keyboard.cpp -o build/akko_keyboard_driver_test.exe
	./build/akko_keyboard_driver_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/game_overlay_test.cpp -o build/game_overlay_test.exe
	./build/game_overlay_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/menu_devices_test.cpp -o build/menu_devices_test.exe
	./build/menu_devices_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/device_join_test.cpp src/device_prefs.cpp -o build/device_join_test.exe
	./build/device_join_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Wextra tests/startup_test.cpp src/startup.cpp -o build/startup_test.exe -ladvapi32
	./build/startup_test.exe

# Every tests/*_test.cpp must be built here or in tests/CMakeLists.txt, otherwise CI never runs it.
test-registered:
	@list="$$(cat Makefile tests/CMakeLists.txt)"; bad=0; for f in tests/*_test.cpp; do case "$$list" in *[/\ ]"$${f##*/}"*) ;; *) echo "$$f is not registered in the Makefile"; bad=1;; esac; done; exit $$bad

test-update-core:
	@mkdir -p build
	$(CXX) -std=c++17 -O2 -Wall tests/update_core_test.cpp src/update_core.cpp -o build/update_core_test.exe
	./build/update_core_test.exe

test-update-signature: build/version.h
	@mkdir -p build
	$(CXX) -std=c++17 -O2 -Wall tests/update_signature_test.cpp src/update_signature.cpp -o build/update_signature_test.exe -lbcrypt
	./build/update_signature_test.exe

test-update-win: build/version.h build/app_res.o
	@mkdir -p build
	$(CXX) -std=c++17 -O2 -Wall -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 tests/update_win_test.cpp src/update_core.cpp src/update_signature.cpp src/i18n.cpp src/krispy_win.cpp src/krispy_ui.cpp src/pixel_gear.cpp build/app_res.o \
	    -o build/update_win_test.exe -lwinhttp -lbcrypt -lcomctl32 -lversion -lole32 -loleaut32 -ldwmapi -lgdi32
	./build/update_win_test.exe

FORCE:

.PHONY: clean test test-registered test-update-core test-update-win test-update-signature FORCE
