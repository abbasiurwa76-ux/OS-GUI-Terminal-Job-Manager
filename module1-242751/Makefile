# Owner: Farooq, 242751

CXX = g++
CXXFLAGS = -std=c++17 -Wall -Wextra -O2 -pthread -MMD -MP

.RECIPEPREFIX := >

TARGET = gtjm-exec

OBJECTS = main.o parser.o executor.o history.o batch_scheduler.o

all: $(TARGET)

$(TARGET): $(OBJECTS) ../common/libgtjm.a
>$(CXX) $(CXXFLAGS) $(OBJECTS) ../common/libgtjm.a -o $(TARGET)

%.o: %.cpp
>$(CXX) $(CXXFLAGS) -c $< -o $@

.PHONY: all clean FORCE

../common/libgtjm.a: FORCE
>$(MAKE) -C ../common

FORCE:

clean:
>rm -f $(OBJECTS) $(OBJECTS:.o=.d) $(TARGET)

-include $(OBJECTS:.o=.d)
