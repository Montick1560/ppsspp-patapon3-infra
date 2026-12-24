set(R ${MONTICK_RUNTIME})
if(ANDROID)
    set(WS_SOURCE ../Lab/obj/ws_posix.cpp)  # Java does the TLS there
    set(RANDOM_SOURCE random_android.cpp)
else()
    set(WS_SOURCE ${R}/src/net/ws_posix.cpp)
    set(RANDOM_SOURCE ${R}/src/net/secure_random.cpp)
endif()
set(P3 ${R}/../games/patapon3/runtime)
add_library(montick STATIC ${P3}/p3_presence.cpp ${P3}/p3_presence_text.cpp ${P3}/p3_achievements.cpp bridge.cpp ../Lab/obj/np2.cpp ${WS_SOURCE}
    ${R}/src/hle/psp_hle_np.cpp ${R}/src/hle/psp_hle_inet.cpp
    ${R}/third_party/monocypher/monocypher.c
    ${R}/src/net/infra_client.cpp
    ${R}/src/net/infra_stats.cpp
    ${R}/src/net/link_stats.cpp
    ${R}/src/net/direct_link.cpp
    ${R}/src/net/turn.cpp
    ${R}/src/net/stun_auth.cpp
    ${R}/src/net/direct_path.cpp
    ${R}/src/net/direct_crypto.cpp
    ${R}/src/net/stun.cpp
    ${RANDOM_SOURCE}
    ${R}/src/net/infra_protocol.cpp
    ${R}/src/net/relay_conn.cpp
    ${R}/src/net/relay_protocol.cpp
    ${R}/src/net/np2_rooms.cpp
    ${R}/src/net/np2_structs.cpp
    ${R}/src/net/p2p_stream.cpp
    ${R}/src/net/online_ident.cpp
    ${R}/src/net/ws_frame.cpp
)
target_include_directories(montick BEFORE PRIVATE shim ${P3} ${R}/include ${R}/third_party/nlohmann ${R}/third_party/monocypher)
target_compile_definitions(montick PRIVATE PSPRECOMP_HAVE_WS_POSIX=1)
if(ANDROID)
    target_compile_definitions(montick PRIVATE PSPRECOMP_WS_ANDROID=1)
else()
    find_package(OpenSSL 3 REQUIRED)
    target_link_libraries(montick PUBLIC OpenSSL::SSL OpenSSL::Crypto)
endif()
target_compile_options(montick PRIVATE -fexceptions $<$<COMPILE_LANGUAGE:CXX>:-frtti>)
