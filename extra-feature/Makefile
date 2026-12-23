# Owner: Muhammad Farooq, 242751

CXX = g++
CXXFLAGS = -std=c++17 -Wall -Wextra -O2 -pthread

.RECIPEPREFIX := >

all: gtjm-rt

gtjm-rt: rt_launcher.cpp
>$(CXX) $(CXXFLAGS) rt_launcher.cpp -o gtjm-rt

clean:
>rm -f gtjm-rt

.PHONY: all clean
