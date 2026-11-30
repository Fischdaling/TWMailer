#include <arpa/inet.h>
#include <ldap.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cerrno>
#include <charconv>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <ostream>
#include <string>
#include <vector>

#pragma GCC diagnostic ignored \
    "-Wunused-parameter"  // TODO: Only for development, remove later. This is
                          // to avoid warnings for unused parameters in the
                          // handleClient function.

#define MAX 80
std::string spoolDir;
namespace {  // namespace for LDAP constants, so they are not visible outside
             // this file
constexpr char LDAP_URI[] = "ldap://ldap.technikum-wien.at:389";
constexpr char LDAP_SEARCH_BASE[] = "dc=technikum-wien,dc=at";
}  // namespace

void print_usage(char* programm_name);
bool send_all(int socket_fd, const std::string& data);
bool receive_line(int clientSocket, std::string& buffer, std::string& line);
bool receiveMessage(int clientSocket, std::string& buffer, std::string& body);
void createFile(std::string& subject, std::string& sender,
                std::string& receiver, std::string& body);
std::vector<std::filesystem::path> list_messages(const std::string& username);
bool read_message(const std::string& username, const std::string& messageNumber,
                  std::string& response);
int delete_message(const std::string& username,
                   const std::string& messageNumber);
int runServer(int port);
int createListeningSocket(int port);
bool authenticateLdap(const std::string& username, const std::string& password);
void handleClient(int clientSocket, std::string clientIP);

int main(int argc, char* argv[]) {
  char* programm_name = argv[0];
  if (argc != 3) {
    print_usage(programm_name);
    return EXIT_FAILURE;
  }

  int port;
  size_t pos;  // position of parsed numbers (shows where parser stopped)
  spoolDir = argv[2];

  try {
    port = std::stoi(argv[1], &pos);

    if (strlen(argv[1]) != pos) {
      print_usage(programm_name);
      return EXIT_FAILURE;
    }

    if (port < 1 || port > 65535) {
      print_usage(programm_name);
      return EXIT_FAILURE;
    }

  } catch (std::exception& e) {
    std::cerr << e.what() << std::endl;
    return EXIT_FAILURE;
  }

  if (!std::filesystem::exists(spoolDir)) {
    std::filesystem::create_directories(spoolDir);
  }

  if (runServer(port) != 0) {
    std::cerr << "connection failed qwq" << std::endl;
    return EXIT_FAILURE;
  } else {
    std::cerr << "connection worki yaay" << std::endl;
    return EXIT_SUCCESS;
  }
}  // TODO: fehlt do a catch?

void print_usage(char* programm_name) {
  fprintf(stderr, "Usage: %s <port>  <mail-spool-directoryname>\n\n",
          programm_name);
}

bool send_all(
    int socket_fd,
    const std::string& data) {  // This method helps my send_message method. It
                                // assures that every Byte is properly sent.

  size_t total_sent = 0;

  while (total_sent < data.size()) {
    ssize_t bytes_sent = send(socket_fd, data.c_str() + total_sent,
                              data.size() - total_sent, MSG_NOSIGNAL);

    if (bytes_sent == -1) {
      if (errno == EINTR) {
        continue;
      }

      perror("Sending failed");
      return false;
    }

    if (bytes_sent == 0) {
      std::cerr << "Sending failed: No bytes sent." << std::endl;
      return false;
    }

    total_sent += bytes_sent;
  }

  return true;
}

bool receive_line(int clientSocket, std::string& buffer, std::string& line) {
  while (true) {
    size_t pos = buffer.find('\n');

    if (pos != std::string::npos) {  // if there isn't a \n in the string, pos
                                     // gets set to npos
      line = buffer.substr(0, pos);  // copy the line to line
      buffer.erase(0, pos + 1);      // remove the copied line and the \n
      return true;
    }

    char received[1024];
    ssize_t n = recv(clientSocket, received, sizeof(received), 0);
    if (n < 0) {
      std::cerr << "recv failed" << std::endl;  /// if 0 SUCCESS if -1 ERRROORR
      return false;
    }
    if (n == 0) {
      return false;
    }
    buffer.append(received, n);
  }
}

bool receiveMessage(int clientSocket, std::string& buffer, std::string& body) {
  std::string line;
  while (receive_line(clientSocket, buffer, line)) {
    if (line == ".") {
      return true;
    }
    body += line + "\n";
  }
  return false;
  /*
      char buffer[1024] = {0};
      ssize_t n = recv(clientSocket, buffer, sizeof(buffer)-1, 0); // buffer
     size -1 sowe don't get the \0 if (n < 0){ std::cerr << "recv failed"
     <<std::endl; /// if 0 SUCCESS if -1 ERRROORR return EXIT_FAILURE;
      }
      buffer[n] = '\0'; // add to let cout know when to stopp

      std::cout << "Message from client: " << buffer << std::endl;
      return EXIT_SUCCESS;
      */
}

void createFile(std::string& subject, std::string& sender,
                std::string& receiver, std::string& body) {
  std::filesystem::path userDir = std::filesystem::path(spoolDir) / receiver;

  if (!std::filesystem::exists(userDir)) {
    std::filesystem::create_directories(userDir);
  }
  int next = 1;
  for (const auto& entry : std::filesystem::directory_iterator(userDir)) {
    try {
      next = std::max(next, std::stoi(entry.path().stem().string()) + 1);
    } catch (const std::exception&) {
    }  // ignore files that aren't numbers
  }
  std::ofstream mail(userDir / (std::to_string(next) + ".txt"));

  mail << "sender: " << sender << std::endl;
  mail << "receiver: " << receiver << std::endl;
  mail << "subject: " << subject << std::endl;
  mail << "body: " << body << std::endl;

  mail.close();
}

std::vector<std::filesystem::path> list_messages(const std::string& username) {
  std::vector<std::filesystem::path> files;
  std::filesystem::path userDir = std::filesystem::path(spoolDir) / username;

  if (!std::filesystem::exists(userDir)) {
    return {};
  }

  for (const auto& entry : std::filesystem::directory_iterator(userDir)) {
    files.push_back(entry);
  }
  return files;
}

bool read_message(const std::string& username, const std::string& messageNumber,
                  std::string& response) {
  std::filesystem::path userDir = std::filesystem::path(spoolDir) / username;
  std::string filepath = userDir.string() + "/" + messageNumber + ".txt";
  std::string line;

  std::ifstream file(filepath);
  if (!file.is_open()) {
    std::cerr << "Failed to open file: " << filepath << std::endl;
    return false;
  }

  while (std::getline(file, line)) {
    response.append(line).append("\n");
  }
  response.append("\n.\n");
  return true;
}

int delete_message(const std::string& username,
                   const std::string& messageNumber) {
  std::filesystem::path userDir = std::filesystem::path(spoolDir) / username;
  std::string filepath = userDir.string() + "/" + messageNumber + ".txt";

  return std::remove(filepath.data());
}

int createListeningSocket(int port) {
  int serverSocket = socket(AF_INET, SOCK_STREAM, 0);

  if (serverSocket < 0) {
    std::cerr << "socket failed" << std::endl;
    return -1;
  }

  sockaddr_in serverAddr{};  // {} initialize it empty
  serverAddr.sin_family = AF_INET;
  serverAddr.sin_port =
      htons(port);  // big endian, network byte order; htons = Host (byte order)
                    // To Network (byte order) Short
  serverAddr.sin_addr.s_addr = INADDR_ANY;

  int opt = 1;
  setsockopt(serverSocket, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

  if (bind(serverSocket, (sockaddr*)&serverAddr, sizeof(serverAddr)) != 0) {
    std::cerr << "bind failed" << std::endl;  /// if 0 SUCCESS if -1 ERRROORR
    close(serverSocket);
    return -1;
  }

  if (listen(serverSocket, 5) !=
      0) {  // n ist the number of requests able to queue concurrenttly
    std::cerr << "listen failed" << std::endl;
    close(serverSocket);
    return -1;
  }

  return serverSocket;
}

int runServer(int port) {
  int serverSocket = createListeningSocket(port);
  if (serverSocket < 0) {
    return EXIT_FAILURE;
  }

  while (true) {  // TODO: CTRL+C to stop the server
    // int clientSocket = accept(serverSocket, nullptr, nullptr); -> nullptr
    // before blocking ip after too many user attempts was required

    sockaddr_in clientAddr{};  // {} initialize it empty
    socklen_t clientAddrLen = sizeof(clientAddr);

    int clientSocket =
        accept(serverSocket, (sockaddr*)&clientAddr, &clientAddrLen);
    if (clientSocket < 0) {
      if (errno == EINTR) {  // TODO: nomml nochluaga
        continue;
      }

      perror("accept");
      break;
    }

    char ipBuffer[INET_ADDRSTRLEN];
    if (inet_ntop(AF_INET, &clientAddr.sin_addr, ipBuffer, sizeof(ipBuffer)) ==
        nullptr) {
      perror("inet_ntop");
      close(clientSocket);
      continue;
    }

    handleClient(clientSocket, std::string(ipBuffer));
  }

  close(serverSocket);
  return EXIT_FAILURE;
}

bool authenticateLdap(const std::string& username,
                      const std::string& password) {

  //Step 1: Validate username and password format -> ccddcddd                   
  const auto isLowercaseLetter = [](char value) {
    return value >= 'a' && value <= 'z';
  };
  const auto isDigit = [](char value) { return value >= '0' && value <= '9'; };

  if (username.size() != 8 || password.empty() ||
      !isLowercaseLetter(username[0]) || !isLowercaseLetter(username[1]) ||
      !isDigit(username[2]) || !isDigit(username[3]) ||
      !isLowercaseLetter(username[4]) || !isDigit(username[5]) ||
      !isDigit(username[6]) || !isDigit(username[7])) {
    return false;
  }

  //Step 2:
  LDAP* ldapHandle = nullptr;
  int result = ldap_initialize(&ldapHandle, LDAP_URI);
  
  if (result != LDAP_SUCCESS) {
    std::cerr << "LDAP initialization failed: " << ldap_err2string(result)
              << std::endl;
    if (ldapHandle != nullptr) {
      ldap_unbind_ext_s(ldapHandle, nullptr, nullptr);
    }
    return false;
  }
  if (ldapHandle == nullptr) {
    std::cerr << "LDAP initialization returned no connection handle."
              << std::endl;
    return false;
  }

  const auto closeLdapConnection = [ldapHandle]() {
    ldap_unbind_ext_s(ldapHandle, nullptr, nullptr);
  };

  //step 3: set ldap options for protocol version and timeouts
  int protocolVersion = LDAP_VERSION3;
  result =
      ldap_set_option(ldapHandle, LDAP_OPT_PROTOCOL_VERSION, &protocolVersion);
  if (result != LDAP_OPT_SUCCESS) {
    std::cerr << "Failed to set LDAP protocol version." << std::endl;
    closeLdapConnection();
    return false;
  }

  //step 4: set ldap options for timeouts
  const timeval ldapTimeout{5, 0};
  result = ldap_set_option(ldapHandle, LDAP_OPT_NETWORK_TIMEOUT, &ldapTimeout);
  if (result != LDAP_OPT_SUCCESS) {
    std::cerr << "Failed to set LDAP network timeout." << std::endl;
    closeLdapConnection();
    return false;
  }
  result = ldap_set_option(ldapHandle, LDAP_OPT_TIMEOUT, &ldapTimeout);
  if (result != LDAP_OPT_SUCCESS) {
    std::cerr << "Failed to set LDAP operation timeout." << std::endl;
    closeLdapConnection();
    return false;
  }

  //step 5: start TLS
  result = ldap_start_tls_s(ldapHandle, nullptr, nullptr);
  if (result != LDAP_SUCCESS) {
    std::cerr << "LDAP StartTLS failed: " << ldap_err2string(result)
              << std::endl;
    closeLdapConnection();
    return false;
  }

  //step 6: bind to LDAP server with provided credentials
  const std::string bindDn =
      "uid=" + username + ",ou=people," + LDAP_SEARCH_BASE;
  std::string bindPassword = password;
  berval credentials{};
  credentials.bv_len = bindPassword.size();
  credentials.bv_val = bindPassword.data();

  result = ldap_sasl_bind_s(ldapHandle, bindDn.c_str(), LDAP_SASL_SIMPLE,
                            &credentials, nullptr, nullptr, nullptr);
  if (result != LDAP_SUCCESS) {
    std::cerr << "LDAP bind failed: " << ldap_err2string(result) << std::endl;
  }
  closeLdapConnection();
  return result == LDAP_SUCCESS;
}

void handleClient(int clientSocket, std::string clientIP) {
  bool authenticated = false;
  std::string authenticatedUsername;

  std::string buffer, requestType;
  while (receive_line(clientSocket, buffer, requestType)) {
    if (requestType == "QUIT") {
      break;
    }

    if (requestType == "LOGIN") {
      if (authenticated) {
        send_all(clientSocket, "ERR\n");
        break;
      }

      std::string username, password;
      if (!receive_line(clientSocket, buffer, username) ||
          !receive_line(clientSocket, buffer, password)) {
        break;  // client vanished mid-command
      }

      const bool loginSucceeded = authenticateLdap(username, password);
      password.clear();  // Clear the password from memory for security reasons

      if (loginSucceeded) {
        authenticated = true;
        authenticatedUsername = username;
        if (!send_all(clientSocket, "OK\n")) {
          break;
        }
      } else if (!send_all(clientSocket, "ERR\n")) {
        break;
      }

      //Options for authenticated users
    } else if (!authenticated) {
      send_all(clientSocket, "ERR\n");
      break;

    } else if (requestType == "SEND") {
      std::string receiver, subject, body;
      bool complete = receive_line(clientSocket, buffer, receiver) &&
                      receive_line(clientSocket, buffer, subject) &&
                      receiveMessage(clientSocket, buffer, body);
      if (!complete) break;  // client vanished mid-command

      if (subject.size() > MAX) {
        send_all(clientSocket, "ERR\n");
      } else {
        createFile(subject, authenticatedUsername, receiver, body);
        // save it, then OK or ERR depending on whether saving worked
        send_all(clientSocket, "OK\n");
      }
    } else if (requestType == "LIST") {
      std::vector<std::filesystem::path> files =
          list_messages(authenticatedUsername);
      std::string response = std::to_string(files.size()) + "\n";

      for (const auto& file : files) {
        std::ifstream mail(file);
        std::string sender, receiver, subject;
        std::getline(mail, sender);
        std::getline(mail, receiver);
        std::getline(mail, subject);
        response += subject + "\n";
      }
      send_all(clientSocket, response);

    } else if (requestType == "READ") {
      std::string messageNumber;

      if (!receive_line(clientSocket, buffer, messageNumber)) {
        break;
      }

      std::string content;
      if (!read_message(authenticatedUsername, messageNumber, content)) {
        if (!send_all(clientSocket, "ERR\n")) {
          break;
        }
      } else if (!send_all(clientSocket, "OK\n" + content)) {
        break;
      }

    } else if (requestType == "DEL") {
      std::string messageNumber;
      receive_line(clientSocket, buffer, messageNumber);

      if (delete_message(authenticatedUsername, messageNumber) == 0) {
        send_all(clientSocket, "OK\n");
      } else {
        send_all(clientSocket, "ERR\n");
      }
    }
  }

  close(clientSocket);
}
