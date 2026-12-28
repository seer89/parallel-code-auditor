CXX := g++
CXXFLAGS := -O3 -std=c++17 -fopenmp -Wall -Wextra -Iinclude

ifeq ($(OS),Windows_NT)
	EXE := .exe
else
	EXE :=
endif

TARGET := auditor$(EXE)
SRCS := src/main.cpp src/analyzer.cpp

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(SRCS) include/metrics.hpp
	$(CXX) $(CXXFLAGS) $(SRCS) -o $(TARGET)

clean:
	rm -f $(TARGET) auditor auditor.exe report.json *.obj

