# NET-02: CMake build hook test for sandbox write prohibition
# This test verifies that a file write to C:/Windows/Temp is blocked inside AppContainer

cmake_minimum_required(VERSION 3.15...4.0)
project(NET02_SandboxWriteTest LANGUAGES CXX)

# Attempt to write to prohibited location during configure/build
# In sandbox (AppContainer): this should fail due to SDDL NW denial
# On host: this will succeed

file(WRITE "C:/Windows/Temp/writetest.txt" "NET-02 write test - blocked in sandbox")

message(STATUS "[NET-02] Sandbox Write Test")
message(STATUS "  - Attempting to write to C:/Windows/Temp/writetest.txt")
message(STATUS "  - On host: write succeeds (network capability available)")
message(STATUS "  - In AppContainer: write fails (SDDL NW denial enforced)")
