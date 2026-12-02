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
#include <map>
#include <ostream>
#include <string>
#include <vector>

// TODO: usernmae und pw vu client eingabe ned vertraua!

// #pragma GCC diagnostic ignored"-Wunused-parameter"  // TODO: Only for
// development, remove later. This is
//  to avoid warnings for unused parameters in the
//  handleClient function.

#define MAX 80
std::string spoolDir;
std::string blockedIPsFile;

namespace {  // namespace for LDAP constants, so they are not visible outside
             // this file
constexpr char LDAP_URI[] = "ldap://ldap.technikum-wien.at:389";
constexpr char LDAP_SEARCH_BASE[] = "dc=technikum-wien,dc=at";
enum class LdapAuthResult {
  Success,
  InvalidCredentials,
  Error
};  // We want to block users with too many login attempts, so wrong pw logins
    // have to be counted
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
LdapAuthResult authenticateLdap(const std::string& username,
                                const std::string& password);
void handleClient(int clientSocket, std::string clientIP,
                  std::map<std::string, int>& counterFailedLoginAttempts);
bool addIPBlocker(const std::string& clientIP);

bool isIPAllowed(const std::string& clientIP) {
  // https://www.geeksforgeeks.org/cpp/read-a-file-line-by-line-in-cpp/
  // https://www.geeksforgeeks.org/cpp/cpp-string-functions/

  // TODO: Thread Schutz für blockedIPsFile
  std::ifstream blockedIPFile(blockedIPsFile);
  if (!blockedIPFile) {
    std::cerr << "Failed to open blocked IP file" << std::endl;
    return false;
  }

  // Time NOW
  auto timeNow = std::chrono::system_clock::now();
  std::time_t timeNowTimestamp = std::chrono::system_clock::to_time_t(timeNow);
  
  //Go through the file
  std::string line;
  std::string blockedIP;
  std::string unlockTimeText;
  std::time_t unlockTimestamp;
  while (std::getline(blockedIPFile, line)) {
    blockedIP = line.substr(0, line.find(';'));
    
    if (blockedIP == clientIP) {     
      
      unlockTimeText = line.substr(line.find(';') + 1);
      
      auto [ptr, errorCode] = std::from_chars(unlockTimeText.data(), unlockTimeText.data() + unlockTimeText.size(), unlockTimestamp);

      if (errorCode == std::errc()){
         std::cout << "DEBUG: Parsed unlock timestamp: " << unlockTimestamp << std::endl;
      } else {
        std::cerr << "Failed to parse unlock timestamp for IP " << clientIP << std::endl;
        return false;  // treat as blocked if parsing fails
      }
       
      
      if (timeNowTimestamp < unlockTimestamp) { 
        std::cout << "DEBUG: IP " << clientIP << " is blocked" << std::endl;      
        return false;  // IP is blocked
      }
    }

    
  }
  
  return true;  // IP is allowed (not blocked)
}

int main(int argc, char* argv[]) {
  char* programm_name = argv[0];
  if (argc != 3) {
    print_usage(programm_name);
    return EXIT_FAILURE;
  }

  int port;
  size_t pos;  // position of parsed numbers (shows where parser stopped)
  spoolDir = argv[2];
  blockedIPsFile = "blocked_ips.txt";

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

  if (!std::filesystem::exists(blockedIPsFile) ||
      !std::filesystem::is_regular_file(blockedIPsFile)) {
    std::cout << "File does not exist yet" << std::endl;
    std::ofstream file(blockedIPsFile);
    if (!file) {
      std::cerr << "Could not create blocked IP file\n";
      return EXIT_FAILURE;
    }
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

  // https://en.cppreference.com/cpp/container/map
  std::map<std::string, int>
      counterFailedLoginAttempts;  // Track failed login attempts per IP

  while (true) {  // TODO: CTRL+C to stop the server
    // int clientSocket = accept(serverSocket, nullptr, nullptr); -> nullptr
    // before blocking ip after too many user attempts was required

    // sockaddr_in is a IP4 specific struct to store the client address
    // information
    sockaddr_in clientAddr{};
    socklen_t clientAddrLen = sizeof(clientAddr);

    // accept expects a generic sockaddr pointer -> cast sockaddr_in to sockaddr
    // with (sockaddr*)&clientAddr the incoming connection will be stored in our
    // struct clientAddr; clientSocket is the file descriptor for the accepted
    // connection
    // https:beej.us/guide/bgnet/html/split/system-calls-or-bust.html#acceptthank-you-for-calling-port-3490.
    int clientSocket =
        accept(serverSocket, (sockaddr*)&clientAddr, &clientAddrLen);

    if (clientSocket < 0) {  //-1 means error
      if (errno == EINTR) {  // TODO: nomml nochluaga
        continue;
      }

      perror("accept");
      break;  // except for EINTR, all accept errors are treated as fatal ->
              // close server socket and EXIT_FAILURE
    }

    // Convert clientIP from binary format to string
    // https://stackoverflow.com/questions/5328070/how-to-convert-string-to-ip-address-and-vice-versa
    // https://man7.org/linux/man-pages/man3/inet_ntop.3.html
    char clientIPText[INET_ADDRSTRLEN];
    if (inet_ntop(AF_INET, &clientAddr.sin_addr, clientIPText,
                  sizeof(clientIPText)) == nullptr) {
      perror("inet_ntop");
      close(clientSocket);
      continue;
    }

    // CHECK IF IP IS BLOCKED
    if (!isIPAllowed(std::string(clientIPText))) {
      close(clientSocket);
      continue;
    }else{
      std::cout << "Debug: IP " << clientIPText << " is allowed" << std::endl;      
      handleClient(clientSocket, std::string(clientIPText),
      counterFailedLoginAttempts);
    }
  }

  // TODO: THREADS: make sure runServer doesn't return until all client threads
  // are handled and closed (serverSocket and map!)
  close(serverSocket);
  return EXIT_FAILURE;
}

LdapAuthResult authenticateLdap(const std::string& username,
                                const std::string& password) {
  // https://linux.die.net/man/3/ldap

  // Step 1: Validate username and password format -> ccddcddd
  const auto isLowercaseLetter = [](char value) {
    return value >= 'a' && value <= 'z';
  };
  const auto isDigit = [](char value) { return value >= '0' && value <= '9'; };

  if (username.size() != 8 || password.empty() ||
      !isLowercaseLetter(username[0]) || !isLowercaseLetter(username[1]) ||
      !isDigit(username[2]) || !isDigit(username[3]) ||
      !isLowercaseLetter(username[4]) || !isDigit(username[5]) ||
      !isDigit(username[6]) || !isDigit(username[7])) {
    return LdapAuthResult::InvalidCredentials;
  }

  // Step 2: setup LDAP connection
  //  https://linux.die.net/man/3/ldap_initialize
  // Reference line 68 in LDAPSample exercise moodle (license included in the
  // project folder)
  int returnCode = 0;
  LDAP* ldapHandle;  // ldap.h

  returnCode = ldap_initialize(
      &ldapHandle, LDAP_URI);  // take hostname and port (LDAP_URI) and
                               // initiazlize the client handle (ldapHandle) for
                               // the connection to the LDAP server

  if (returnCode != LDAP_SUCCESS) {
    fprintf(stderr, "ldap_init failed\n");
    // no unbind here because ldpaHandle has nothing to unbind yet, it is not
    // initialized
    return LdapAuthResult::Error;
  }

  // step 2.2: set ldap version
  //  https://linux.die.net/man/3/ldap_set_option

  int protocolVersion =
      LDAP_VERSION3;  // Version 3 most recent version; TLS requires Version 3

  // in ldapHandle set the option LDAP_OPT_PROTOCOL_VERSION to the value of
  // protocolVersion (LDAP_VERSION3)
  returnCode =
      ldap_set_option(ldapHandle, LDAP_OPT_PROTOCOL_VERSION, &protocolVersion);

  if (returnCode != LDAP_OPT_SUCCESS) {
    std::cerr << "Failed to set LDAP protocol version."
              << ldap_err2string(returnCode) << std::endl;
    ldap_unbind_ext_s(
        ldapHandle, NULL,
        NULL);  // close LDAP session and free the connection resources
    return LdapAuthResult::Error;
  }

  // STEP: 2.3: start connection with TLS
  //(sorry für den langen Kommentar ...)

  // https://linux.die.net/man/3/ldap_start_tls_s
  // int ldap_start_tls_s(LDAP *ld,
  //                      LDAPControl **serverctrls,
  //                      **clientctrls);

  /*
  WHY TLS?
  TLS (Transport Layer Security) is a cryptographic protocol that provides
  secure communication over a network It is used to encrypt data transmitted
  between a client and a server, ensuring confidentiality, integrity, and
  authenticity of the communication. In the context of LDAP (Lightweight
  Directory Access Protocol), TLS is used to secure the communication between an
  LDAP client and an LDAP server. It helps protect sensitive information, such
  as usernames, passwords, and other directory data, from being intercepted or
  tampered with during transmission. TLS is important for LDAP because it helps
  prevent eavesdropping, man-in-the-middle attacks, and data breaches.
  */

  /* LDAP controls (serverctrls and clientctrls) are optional extensions
  attached to an LDAP operation to request extra behavior or provide additional
  information. serverctrls are sent to the server; clientctrls are handled
  client-side. StartTLS typically needs neither, so both are NULL. For example,
  ldap_search_ext_s() can use a server-side sort control to sort search results
  before they are returned.
  */

  /*
    Establishes the LDAP connection if needed (We didn't open the connection
    before only initialized), requests StartTLS, and performs the TLS handshake.
    On success, subsequent LDAP operations on this connection are encrypted.
    Server identity is verified only if certificate verification is enabled and
    succeeds. On failure, the function returns an LDAP error.

    TODO: server certificate kommentar
  */

  returnCode = ldap_start_tls_s(ldapHandle, nullptr, nullptr);
  if (returnCode != LDAP_SUCCESS) {
    std::cerr << "LDAP StartTLS failed: " << ldap_err2string(returnCode)
              << std::endl;
    ldap_unbind_ext_s(ldapHandle, NULL, NULL);
    return LdapAuthResult::Error;
  }

  // STEP 3: bind to LDAP server with provided credentials
  // step 3.1: create the bind DN (distinguished name) for the user
  const std::string bindUsernameDN =
      "uid=" + username + ",ou=people," +
      LDAP_SEARCH_BASE;  // This is the LDAP distinguised name (DN) example:
  // uid=if24b092,ou=people,dc=technikum-wien,dc=at

  // step 3.2: create the berval struct for the password
  std::string bindPassword = password;

  berval credentials{};  // berval is a struct from the OPEN LDAP library (llber
                         // in makefile)
  credentials.bv_len = bindPassword.size();
  credentials.bv_val = bindPassword.data();

  // step 3.3: perform the bind operation using the bind DN and password

  /*
  https://linux.die.net/man/3/ldap_sasl_bind_s
   int ldap_sasl_bind_s(
            LDAP *ld,
            const char *dn,
            const char *mechanism,
            struct berval *cred,
            LDAPControl *sctrls[],
            LDAPControl *cctrls[],
            struct berval **servercredp);

  This is where the actual authentication happens.
  The ldap_sasl_bind_s function is used to bind (authenticate) to the LDAP
  server using the provided credentials. It takes the LDAP handle, the
  distinguished name (DN) of the user, the authentication mechanism (in this
  case, simple bind), the credentials (password), and optional server and client
  controls. If the bind operation is successful, it returns LDAP_SUCCESS;
  otherwise, it returns an error code indicating the reason for failure.
  */

  /*
  SASL (Simple Authentication and Security Layer)
  https://linux.die.net/man/3/ldap_sasl_bind_s
*/

  returnCode = ldap_sasl_bind_s(
      ldapHandle,
      bindUsernameDN
          .c_str(),      // c_str() adds required null terminator '\0' to the DN
                         // string -
                         // uid=if24b092,ou=people,dc=technikum-wien,dc=at\0
      LDAP_SASL_SIMPLE,  // authentication mechanism (simple bind with username
                         // and password)
      &credentials,      // pw
      nullptr,           // serverctrls
      nullptr,           // clientctrls
      nullptr);          // servercredp - not needed for simple bind

  if (returnCode == LDAP_INVALID_CREDENTIALS) {
    ldap_unbind_ext_s(ldapHandle, NULL, NULL);
    return LdapAuthResult::InvalidCredentials;
  }
  if (returnCode != LDAP_SUCCESS) {
    std::cerr << "LDAP bind failed: " << ldap_err2string(returnCode)
              << std::endl;
    ldap_unbind_ext_s(ldapHandle, NULL, NULL);
    return LdapAuthResult::Error;
  }
  ldap_unbind_ext_s(ldapHandle, NULL, NULL);
  return LdapAuthResult::Success;  // User is authenticated successfully, return
                                   // success
}

void handleClient(int clientSocket, std::string clientIP,
                  std::map<std::string, int>& counterFailedLoginAttempts) {
  bool authenticated = false;
  std::string authenticatedUsername;

  std::string buffer, requestType;
  while (receive_line(clientSocket, buffer, requestType)) {
    if (requestType == "QUIT") {
      break;
    }

    ////// LOGIN /////////

    if (requestType == "LOGIN") {
      if (authenticated) {//user already logged in -> don't allow another login
        send_all(clientSocket, "ERR\n");
        break;
      }

      std::string username, password;
      if (!receive_line(clientSocket, buffer, username) ||
          !receive_line(clientSocket, buffer, password)) {
        break;  // client vanished mid-command
      }

      // TODO: BLOCK: check if IP is blocked
      // Todo: Where is the blockedIPsFile cleanup? Here?

      const LdapAuthResult loginResult = authenticateLdap(username, password);
      password.clear();  // Clear the password for security reasons

      if (loginResult == LdapAuthResult::Success) {
        authenticated = true;
        authenticatedUsername = username;

        counterFailedLoginAttempts.erase(clientIP);  // delete IP from counterFailedLoginAttempts map; erase
                        // can handle non-existing keys

        if (!send_all(clientSocket, "OK\n")) {
          break;
        }
      } else {
        if (loginResult == LdapAuthResult::InvalidCredentials) {
          std::cout << "Invalid Credentials" << std::endl;

          // counterFailedLoginAttempts[clientIP] replaces the way to big
          // for-loop from before map[clientIP] returns the value (int counter)
          // of that key(string clientIP); if the IP is not yet in the map it
          // conveniently inserts it with the key value (count) set at 0; since
          // failedAttempts is a reference to the value in the map;
          // ++failedAttempts increases the number of failed login attempts in
          // the map
          int& failedAttempts = counterFailedLoginAttempts[clientIP];
          ++failedAttempts;

          if (failedAttempts >= 3) {
            // block IP for 1 minute -> add to file
            if (!addIPBlocker(clientIP)) {
              std::cerr << "Failed to add IP " << clientIP
                        << " to blocked IPs file" << std::endl;
              break;  // Close the connection; the block was not persisted.
            }
            counterFailedLoginAttempts.erase(clientIP);  // fresh start

            break;  // close the connection after blocking the IP
          }
        }

        if (!send_all(clientSocket, "ERR\n")) {
          break;
        }
      }

      continue;
    }

    ///////////// LOGIN ENDE //////////////

    // Options for authenticated users
    if (!authenticated) {
      if (!send_all(clientSocket, "ERR\n")) {
        break;
      }
      break;
    }

    if (requestType == "SEND") {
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

bool addIPBlocker(const std::string& clientIP) {
  // https://en.cppreference.com/cpp/io/basic_ofstream
  std::ofstream blockedIPFile(
      blockedIPsFile,
      std::ios::app);  // append an entry; otherwise the existing file would be
                       // overwritten -> this way it starts adding at the end of
                       // the file
  if (!blockedIPFile) {
    return false;
  }

  // https://en.cppreference.com/cpp/chrono/system_clock/now
  auto unlockTime = std::chrono::system_clock::now() + std::chrono::minutes(1);
  std::time_t unlockTimestamp =
      std::chrono::system_clock::to_time_t(unlockTime);

  blockedIPFile << clientIP << ";" << unlockTimestamp << "\n";

  return true;  // destructor closes the file automatically
}