/*
 * Line-based client. Reads commands from stdin, sends each to the server,
 * prints the reply until END_MARKER.
 * 
 * ChatGPT was used to help in the debugging process of my code.
 *
 *   ./client                     localhost:5001
 *   ./client 10.0.0.5 5001       custom host/port
 *   ./client < commands.txt      scripted (no prompt when stdin isn't a tty)
 */
#define _POSIX_C_SOURCE 200809L
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <dirent.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/wait.h>
#include <poll.h>
#include <signal.h>

#define FILE_DIRECTORY "../TextFileFolder/"

#define DEFAULT_HOST "127.0.0.1" //localhost
#define PORT         5001
#define MAX_LINE     1024 //maximum length of a line that can be read from stdin or sent to the server
#define END_MARKER   ".END."     //this is the marker that indicates the end of a server response

int network_socket;
char currTempFile[MAX_LINE];
static void connectToServer(const char *host, int port){
struct sockaddr_in server_address;
network_socket = socket(AF_INET, SOCK_STREAM, 0); //Ask the OS to create a new TCP socket

if(network_socket < 0){
    perror("cannot connect to server");
    exit(1);
}

memset(&server_address, 0, sizeof(server_address)); //allocate RAM to the connection according to its size

server_address.sin_family = AF_INET; //Tells the server that we are using a standard IPv4 address
server_address.sin_port = htons(port); //Tells the server what port to start listening on (converts port number into network byte order)

inet_pton(AF_INET, host, &server_address.sin_addr); //Converts the IPv4 into binary and saves it to the server address variable

if(connect(network_socket, (struct sockaddr*)&server_address, sizeof(server_address)) < 0){ //Attempt to connect with the server at the address and port specified
perror("Cannot connect to server");
        close(network_socket);
        exit(1);
} 
}

static int isFileAvailable(const char *request){
char response[MAX_LINE]; //A buffer to hold the response that the client gets from the server

if(dprintf(network_socket, "STATUS %s\n", request) < 0){ // Attempt to send request to server
    perror("Send failed");
    return -1;
} 

// Read the server's response
int response_bytes = recv(network_socket, response, sizeof(response) - 1, 0);

if(response_bytes > 0){
response[response_bytes] = '\0'; //add a null terminator at the end so the buffer knows when to stop

if(strncmp(response, "BUSY", 4) == 0){ //strncmp will result in 0 if the two strings are the same
    return 0; //File is in use
}
if(strncmp(response, "AVAILABLE", 9) == 0){
    return 1; //File is available for use
}
}else{
    perror("Receive failed");
    return -1;
}
return -1;
}


void availableFiles(){
    char request[] = "LIST\n";
    char file_list[MAX_LINE]; //Holds the file list
    send(network_socket, request, strlen(request), 0);

    // Receives the server's file list.
    int list_bytes = recv(network_socket, file_list, sizeof(file_list) - 1, 0);
    if(list_bytes > 0){
        file_list[list_bytes] = '\0'; //add a null terminator at the end so the buffer knows when to stop
    }

    // Prints the received list to the client's terminal given that files are separated by commas in the list
    printf("\nFiles on server:\n");

    char *file = strtok(file_list, ",");

    while (file != NULL) {

char *separator = strchr(file, ':');

    if (separator != NULL) {

        *separator = '\0';

        char *filename = file;
        char *status = separator + 1;

        printf("%s <%s>\n", filename, status);
    }

        file = strtok(NULL, ",");
    }

}

int recvBytes(void* byteBuffer, size_t msgLen){
size_t totalBytesReceived = 0;

while(totalBytesReceived < msgLen){
    ssize_t newBytesReceived = recv(network_socket, (char*)byteBuffer + totalBytesReceived, msgLen - totalBytesReceived, 0); //which connection to receive data from, converts byte buffer to a char pointer and add one byte at a time - moves the pointer however many bytes we currently have, how many bytes are left  

    if (newBytesReceived <= 0) {
            return -1;
        }

    totalBytesReceived += (size_t) newBytesReceived;
}
return 0;
}

int nanoFile(char fileName[]){ //receives the original file, creates the temporary copy, and launches Nano

int availability = isFileAvailable(fileName);
if(availability == 0){ //Deadlock prevention: the new user takes the file and the current user gets kicked out
     printf("%s is being edited by another user. Taking it over, they will be kicked out.\n", fileName);
}
if(availability == -1){
     fprintf(stderr, "Error: Could not open the file.\n");
     return 0;
}
char openMessage[MAX_LINE];
snprintf(openMessage, sizeof(openMessage), "OPEN %s\n", fileName);

//Send message to server to open a file name
send(network_socket, openMessage, strlen(openMessage), 0);

    //Receive server's response
    size_t fileSize; //This is where the number of bytes will be stored

    // Receive the file size from the server
if (recvBytes(&fileSize, sizeof(fileSize)) == -1) {
    fprintf(stderr, "Unable to receive file size.\n");
    return 0;
}
    char *fileContents = malloc(fileSize + 1); //Allocate enough memory for the file contents (+1 so an empty file still gets memory)
    if(fileContents == NULL){
        perror("Memory Allocation failed");
        return 0;
    }
// Receive the actual file contents
if (recvBytes(fileContents, fileSize) == -1) {
    fprintf(stderr, "Unable to receive file contents.\n");
    free(fileContents);
    return 0;
}

    // Create temporary file to write file into
    char tempFileName[] = "/tmp/shared_file_XXXXXX"; //Needs six X characters at the end of the file name to generate unique file names (ex: shared_file_1 or shared_file_10)
    int tempFileSocket = mkstemp(tempFileName);

    if(tempFileSocket == -1){
        perror("Temp file cannot be created");
        return 0;
    }

    // Write received contents into temporary file
    size_t totalBytesWritten = 0;

    while (totalBytesWritten < fileSize) {
    ssize_t bytesWritten = write(tempFileSocket, fileContents + totalBytesWritten, fileSize - totalBytesWritten);

    if (bytesWritten <= 0) {
        perror("Unable to write file contents");
        close(tempFileSocket);
        free(fileContents);
        unlink(tempFileName);
        return 0;
    }
    totalBytesWritten += (size_t)bytesWritten;
    }
    close(tempFileSocket);
    free(fileContents);

    strcpy(currTempFile, tempFileName);
    // Launch Nano on temporary file
    pid_t pid = fork(); //Create process ID
    if(pid == 0){ //process is a child
    execlp("nano", "nano", tempFileName, (char *) NULL); //This launches nano with the file requested

    perror("Unable to launch nano"); //Errors only if nano did not launch
   _exit(1); //Exit for good, don't want child process executing rest of program

    }else if( pid > 0){ //process is a parent
    // Wait for nano to finish, but check the server every 200ms. While we're in nano the server
    // only sends something if another user opened this file (KICK) or the server went down.
    while(waitpid(pid, NULL, WNOHANG) == 0){
        struct pollfd server = { network_socket, POLLIN, 0 };
        if(poll(&server, 1, 200) > 0){
            char kickMessage[MAX_LINE];
            int kickBytes = recv(network_socket, kickMessage, sizeof(kickMessage), 0);
            kill(pid, SIGTERM); //nano writes any unsaved changes to <file>.save, restores the terminal and exits
            waitpid(pid, NULL, 0);
            if(kickBytes <= 0){ //server went down, nowhere to save to
                fprintf(stderr, "\nLost connection to the server.\n");
                exit(1);
            }
            // If nano had unsaved changes, they're in <tempfile>.save, so make that the file we send back
            char emergencyFile[MAX_LINE];
            snprintf(emergencyFile, sizeof(emergencyFile), "%s.save", tempFileName);
            rename(emergencyFile, tempFileName); //does nothing if there was no .save file
            printf("\nAnother user opened %s. Saving your changes and closing your nano.\n", fileName);
            return 1; //main() calls nanoCloseSequence next, which sends the file to the server
        }
    }

    }else{ //fork has failed
    perror("Unable to fork the process");
    return 0;
    }
    return 1;
}

void nanoCloseSequence(char *fileName){ //reads the edited temporary file and sends the updated contents to the server

FILE *updatedFile = fopen(currTempFile, "rb"); // The edited file contents are read in binary

    if(updatedFile == NULL){
        perror("Unable to open updated file");
        return;
    }

    fseek(updatedFile,0, SEEK_END); //Moves file pointer to end of edited file
    long updatedFileSize = ftell(updatedFile); //Tells how many bits from start to end of edited file
    rewind(updatedFile);//Moves file pointer back to beginning of the edited file

    if(updatedFileSize < 0){
        perror("Unable to read size of file");
        fclose(updatedFile);
        return;
    }
    char* updatedFileContents = malloc(updatedFileSize); //Allocate memory for the bytes of the edited file

    if(updatedFileContents == NULL && updatedFileSize > 0){
        perror("Cannot allocate memory for updated file");
        fclose(updatedFile);
        return;
    }
    size_t updatedBytes = fread(updatedFileContents, 1, (size_t) updatedFileSize, updatedFile); //destination (store in updatedFileContents), item_size (1 byte each), number_of_items (as many items as in updatedFileSize), file (updatedFile)

    if(updatedBytes != (size_t)updatedFileSize){ //Ensure all the bytes were read
        fprintf(stderr, "Could not read the entire file\n"); //Standard error
        free(updatedFileContents);
        fclose(updatedFile);
        return;
    }

    fclose(updatedFile);

    // Send updated file size to server
send(network_socket, "SAVE\n", 5, 0); //Tells the server that the size and contents of the edited file come next
send(network_socket, &updatedFileSize, sizeof(updatedFileSize), 0);

    // Send updated file contents to server
    send(network_socket, updatedFileContents, (size_t)updatedFileSize, 0);

    // Wait for server's save confirmation
    char saveConfirmation[MAX_LINE];
    int confirmationBytes = recv(network_socket, saveConfirmation, sizeof(saveConfirmation) - 1, 0);

    if (confirmationBytes <= 0){
        fprintf(stderr, "Could not confirm save\n"); //Standard error
        free(updatedFileContents);
        return;
    }

    saveConfirmation[confirmationBytes] = '\0';

    // If another user opened the file right as we closed nano, a KICK arrives before the reply; skip past it
    while(strncmp(saveConfirmation, "KICK", 4) == 0 && strstr(saveConfirmation, "SAVED") == NULL){
        confirmationBytes = recv(network_socket, saveConfirmation, sizeof(saveConfirmation) - 1, 0);
        if(confirmationBytes <= 0) break;
        saveConfirmation[confirmationBytes] = '\0';
    }

    if(strstr(saveConfirmation, "SAVED") == NULL){
        perror("Unable to receive confirmation of save from server");
        free(updatedFileContents);
        return;
    }

    free(updatedFileContents); //Free Resources
    unlink(currTempFile);// Delete temporary file
}

int main(int argc, char *argv[]) {
    const char *host = (argc > 1) ? argv[1] : DEFAULT_HOST; //default host is localhost, take argument if provided
    int port         = (argc > 2) ? atoi(argv[2]) : PORT; //default port is 5001, take argument if provided
    int interactive = isatty(STDIN_FILENO);

    connectToServer(host, port);
    char readCmmand[MAX_LINE];
    for (;;) { //for ever loop
    char file_name[MAX_LINE];
        if (interactive) { 
            printf("> "); fflush(stdout); 
        }
    char user_response[10];
    printf("Would you like to access a file (y/n): ");
    scanf("%9s", user_response);
    if(strncmp(user_response, "y", 1) == 0){
    availableFiles();
    printf("Please enter the file you would like to access: ");
    scanf("%1023s", file_name);
    if(nanoFile(file_name) == 1){
        nanoCloseSequence(file_name);
    }
    }else{
        dprintf(network_socket, "QUIT");
        close(network_socket);
        break;
    }
    }
}