CUDA_HOME ?= /usr/local/cuda
NVCC ?= $(CUDA_HOME)/bin/nvcc
CXX ?= g++

CXXFLAGS ?= -std=c++17 -Wall -Wextra -O3 -I. -I$(CUDA_HOME)/include -DGL_GLEXT_PROTOTYPES=1
CUDA_ARCH ?= sm_80
NVCCFLAGS ?= -std=c++17 -O3 -arch=$(CUDA_ARCH) -I. -I$(CUDA_HOME)/include

LDFLAGS ?= -L$(CUDA_HOME)/lib64 -lEGL -lGL -lcudart -lpthread -ldl

TARGET = vuda_native_probe
TEST_TARGET = test_measurement_window

SRCS_CXX = main.cpp egl_renderer.cpp benchmark_runner.cpp controlled_runner.cpp device_identity_guard.cpp
SRCS_CU = cuda_compute.cu
OBJS = $(SRCS_CXX:.cpp=.o) $(SRCS_CU:.cu=.o)

all: $(TARGET) $(TEST_TARGET)

$(TARGET): $(OBJS)
	$(CXX) -o $@ $^ $(LDFLAGS)

test_measurement_window: tests/test_measurement_window.cpp measurement_window.h
	$(CXX) $(CXXFLAGS) -o $@ $< -lpthread

%.o: %.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

%.o: %.cu
	$(NVCC) $(NVCCFLAGS) -c $< -o $@

clean:
	rm -f $(TARGET) $(TEST_TARGET) *.o

.PHONY: all clean
