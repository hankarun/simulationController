# simrelease: command-line tool that builds release manifests into the store and checks
# install folders against them (simcore/release.h).
add_executable(simrelease main.cpp)
target_link_libraries(simrelease PRIVATE SimControl::simcore CLI11::CLI11)
install(TARGETS simrelease RUNTIME DESTINATION bin COMPONENT tools)
