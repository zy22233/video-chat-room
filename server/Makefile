CXX = g++
CXXFLAGS = -std=c++17 -I. -I./common -Wall -Wextra -pthread
TARGET = server

# 源文件
SRC = main.cpp \
      core/EventLoop.cpp \
      core/TcpConnection.cpp \
      core/Acceptor.cpp \
      session/ClientSession.cpp \
      session/SessionManager.cpp \
      room/Room.cpp \
      room/RoomManager.cpp \
      protocol/MessageDispatcher.cpp \
      data/UserStore.cpp \
      media/UdpRelay.cpp

COMMON_SRC = ./common/protocol.cpp

LIBS = -lpthread

all: $(TARGET)

$(TARGET): $(SRC) $(COMMON_SRC) ./common/protocol.h ./data/UserStore.h
	$(CXX) $(CXXFLAGS) -o $(TARGET) $(SRC) $(COMMON_SRC) $(LIBS)

clean:
	rm -f $(TARGET)

.PHONY: all clean

