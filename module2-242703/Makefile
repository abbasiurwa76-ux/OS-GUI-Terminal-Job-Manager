# Owner: Urwa, 242703
CXX = g++
CXXFLAGS = -std=c++17 -Wall -Wextra -O2 -pthread -MMD -MP
.RECIPEPREFIX := >
TARGET = gtjm-jobd
all: $(TARGET)
$(TARGET): main.o ../common/libgtjm.a
>$(CXX) $(CXXFLAGS) main.o ../common/libgtjm.a -o $@
main.o: main.cpp
>$(CXX) $(CXXFLAGS) -c $< -o $@
../common/libgtjm.a: FORCE
>$(MAKE) -C ../common
FORCE:
clean:
>rm -f main.o main.d $(TARGET)
-include main.d
.PHONY: all FORCE clean
