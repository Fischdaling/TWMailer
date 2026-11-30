CXX      = g++
CXXFLAGS = -std=c++17 -Wall -Wextra -Werror -pedantic

all: twmailer-client twmailer-server

twmailer-client: client/client.cpp client/client.h client/mypw.cpp client/mypw.h
	$(CXX) $(CXXFLAGS) client/client.cpp client/mypw.cpp -o twmailer-client

twmailer-server: server/server.cpp server/server.h
	$(CXX) $(CXXFLAGS) server/server.cpp -o twmailer-server -lldap -llber

clean:
	rm -f twmailer-client twmailer-server
