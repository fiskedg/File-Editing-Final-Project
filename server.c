#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <pthread.h>
#include <dirent.h>
#include <signal.h>
#include <time.h>
#include <sys/stat.h>


#define QUEUE_SIZE 10
#define NUM_WORKERS 6
#define PORT 5001
#define BUFFER_SIZE 4096
#define FILE_DIRECTORY "TextFileFolder/" //where the text files live (only the server touches this folder)
#define KICK_TIMEOUT 5 //seconds to wait for a kicked user to save before taking the file anyway
#define MAX_OPEN 64 //max number of files that can be open at the same time


typedef struct {
    int client_fd;
} task_t;

typedef struct {
    task_t queue[QUEUE_SIZE];
    int front;
    int rear;
    int count;
    int shutdown;
    pthread_mutex_t mutex;
    pthread_cond_t not_empty;
    pthread_cond_t not_full;
    pthread_t workers[NUM_WORKERS];
} thread_pool_t;

// Which client (socket fd) has which file open. Every worker thread shares this,
// so it is only touched while holding files_mutex. An owner of 0 means the slot is free.
char open_files[MAX_OPEN][256];
int open_owner[MAX_OPEN];
pthread_mutex_t files_mutex = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t file_released = PTHREAD_COND_INITIALIZER; // signaled whenever a file is let go

void *worker(void *arg);
void process_command(char *command, int client_fd);
void releaseFiles(int client_fd);

// Like read(), but stops after the first '\n'. Reads one byte at a time so it never
// swallows bytes that belong to the next message (like the file data after "SAVE").
int readLine(int fd, char *buf, int max) {
    int n = 0;
    while (n < max) {
        int r = read(fd, buf + n, 1);
        if (r <= 0) return n > 0 ? n : r;
        if (buf[n++] == '\n') break;
    }
    return n;
}

void handle_client(int client_fd) {
    char buffer[BUFFER_SIZE]; // Local thread-safe buffer

    int n;

    while ((n = readLine(client_fd, buffer, BUFFER_SIZE-1)) > 0) {
        
        buffer[n] = '\0';
        buffer[strcspn(buffer, "\r\n")] = 0; // Strip newlines
        printf("[Worker %lu] Requested: %s\n", (unsigned long)pthread_self(), buffer);
        process_command(buffer, client_fd);
    }
    if (n == -1) {
        perror("read");
    }
    printf("[Worker %lu] Client Disconnected. \n",
    (unsigned long)pthread_self());
    releaseFiles(client_fd); // give back any file this client still had open
    close(client_fd);
}


//initalizes the thread pool and creates the worker threads
void pool_init(thread_pool_t *pool) {
    pool->front = 0;
    pool->rear = 0;
    pool->count = 0;
    pool->shutdown = 0;
    //initalize pool values

    pthread_mutex_init(&pool->mutex, NULL);
    pthread_cond_init(&pool->not_empty, NULL);
    pthread_cond_init(&pool->not_full, NULL);

    //create workers
    for (int i = 0; i < NUM_WORKERS; i++) {
        pthread_create(&pool->workers[i], NULL, worker, pool);
    }
}

void *worker(void *arg) {
    thread_pool_t *pool = (thread_pool_t *)arg;

    while (1) {
        task_t task;

        pthread_mutex_lock(&pool->mutex); //lock mutex and wait for job
        while (pool->count == 0 && !pool->shutdown) {
            pthread_cond_wait(&pool->not_empty, &pool->mutex); 
        }

        if (pool->count == 0 && pool->shutdown) { //shutdown conditon 
            pthread_mutex_unlock(&pool->mutex);
            break;
        } //unlock and break out, returning null

        task = pool->queue[pool->front];
        pool->front = (pool->front + 1) % QUEUE_SIZE; //queue is circular, so we wrap around
        pool->count--; //decrament count of jobs in queue

        pthread_cond_signal(&pool->not_full); 
        pthread_mutex_unlock(&pool->mutex); //unlock the 

        handle_client(task.client_fd); //execute the job.
    }
    return NULL;
}

//thread safe enqueue
//we use mutex to act as a syncronizer 
void pool_push(thread_pool_t *pool, int client_fd) {
    pthread_mutex_lock(&pool->mutex);

    while (pool->count == QUEUE_SIZE && !pool->shutdown) {
        pthread_cond_wait(&pool->not_full, &pool->mutex);
    }

    if (pool->shutdown) {
        pthread_mutex_unlock(&pool->mutex);
        close(client_fd);
        return;
    }

    pool->queue[pool->rear].client_fd = client_fd;
    pool->rear = (pool->rear + 1) % QUEUE_SIZE;
    pool->count++;

    pthread_cond_signal(&pool->not_empty);
    pthread_mutex_unlock(&pool->mutex);
}


int main(void) {
    //create and initalize the thread pool
    thread_pool_t pool;
    pool_init(&pool);
    signal(SIGPIPE, SIG_IGN); // writing to a client that already left shouldn't kill the server
    mkdir(FILE_DIRECTORY, 0755); // create the folder for the text files if it doesn't exist yet

    int server_fd, client_fd;
    struct sockaddr_in server_addr;

    server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd == -1) {
        perror("socket");
        return 1;
    }

    int opt = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    server_addr.sin_family = AF_INET; // Use IPv4
    server_addr.sin_addr.s_addr = INADDR_ANY; // Listen on all interfaces
    server_addr.sin_port = htons(PORT); //assign port to listen on

    if (bind(server_fd, (struct sockaddr *)&server_addr, sizeof(server_addr)) == -1) {
        perror("bind");
        close(server_fd);
        return 1;
    }

    if (listen(server_fd, 5) == -1) {
        perror("listen");
        close(server_fd);
        return 1;
    }

    printf("Snano listening on port %d...\n", PORT);

    while (1) {
        client_fd = accept(server_fd, NULL, NULL);
        if (client_fd == -1) {
            perror("accept");
            continue;
        }

        //delagate client management to worker queue
        pool_push(&pool, client_fd);
    }

    close(server_fd);
    return 0;
}

// Returns the slot holding fileName, or -1 if nobody has it open. Caller must hold files_mutex.
int findFile(const char *fileName) {
    for (int i = 0; i < MAX_OPEN; i++) {
        if (open_owner[i] != 0 && strcmp(open_files[i], fileName) == 0) {
            return i;
        }
    }
    return -1;
}

// Client disconnected: free every file it had open
void releaseFiles(int client_fd) {
    pthread_mutex_lock(&files_mutex);
    for (int i = 0; i < MAX_OPEN; i++) {
        if (open_owner[i] == client_fd) {
            open_owner[i] = 0;
        }
    }
    pthread_cond_broadcast(&file_released); // wake anyone waiting for these files
    pthread_mutex_unlock(&files_mutex);
}

// Blocks things like "../../etc/passwd" so clients can only reach files in FILE_DIRECTORY
int validName(const char *fileName) {
    return fileName != NULL && fileName[0] != '\0' && fileName[0] != '.' && strchr(fileName, '/') == NULL;
}

// Reads exactly len bytes (TCP can split one send() across several reads)
int readExact(int fd, void *buf, size_t len) {
    size_t got = 0;
    while (got < len) {
        ssize_t r = read(fd, (char *)buf + got, len - got);
        if (r <= 0) return -1;
        got += r;
    }
    return 0;
}

// LIST: "name:STATUS,name:STATUS,...\n" in one send, since the client reads it with one recv()
void listFiles(char *directory, int client_fd) {
    char list[BUFFER_SIZE];
    int len = 0;
    DIR *dir = opendir(directory);
    if (dir != NULL) {
        struct dirent *entry;
        while ((entry = readdir(dir)) != NULL && len < (int)sizeof(list) - 300) {
            if (entry->d_name[0] == '.' || entry->d_type == DT_DIR) {
                continue; // skip ".", "..", hidden files and folders
            }
            pthread_mutex_lock(&files_mutex);
            int busy = findFile(entry->d_name) >= 0;
            pthread_mutex_unlock(&files_mutex);
            len += snprintf(list + len, sizeof(list) - len, "%s:%s,", entry->d_name, busy ? "BUSY" : "AVAILABLE");
        }
        closedir(dir);
    }
    len += snprintf(list + len, sizeof(list) - len, "\n");
    send(client_fd, list, len, 0);
}

// INFO <file>: size and last-modified time from the file system
void lastModified(char *fileName, int client_fd) {
    char path[512];
    char when[32];
    struct stat info;
    snprintf(path, sizeof(path), "%s%s", FILE_DIRECTORY, fileName);
    if (stat(path, &info) != 0) {
        dprintf(client_fd, "Error: %s not found\n", fileName);
        return;
    }
    ctime_r(&info.st_mtime, when); // ends with '\n'
    dprintf(client_fd, "%s: %ld bytes, last modified %s", fileName, (long)info.st_size, when);
}

// STATUS <file>: BUSY if someone has it open, AVAILABLE if not (a new name counts as AVAILABLE, SAVE creates it)
void fileStatus(char *fileName, int client_fd) {
    if (!validName(fileName)) {
        dprintf(client_fd, "INVALID\n");
        return;
    }
    pthread_mutex_lock(&files_mutex);
    int busy = findFile(fileName) >= 0;
    pthread_mutex_unlock(&files_mutex);
    dprintf(client_fd, "%s\n", busy ? "BUSY" : "AVAILABLE");
}

// OPEN <file>: give the file to this client. If someone else has it open, kick them out:
// send them KICK, then wait for their client to save and release the file, so this client
// gets their changes. The wait is capped at KICK_TIMEOUT seconds and then the file is taken
// anyway (preemption), so nobody can wait forever: deadlock prevention.
// Reply (what the client expects): the size as a raw size_t, then the file's bytes.
void openFile(char *fileName, int client_fd) {
    if (!validName(fileName)) {
        shutdown(client_fd, SHUT_RDWR); // client checks STATUS first, so only a broken client gets here
        return;
    }

    pthread_mutex_lock(&files_mutex);
    for (int j = 0; j < MAX_OPEN; j++) { // one file per client
        if (open_owner[j] == client_fd) open_owner[j] = 0;
    }
    pthread_cond_broadcast(&file_released);
    int i;
    while ((i = findFile(fileName)) >= 0) { // someone else has it
        int current = open_owner[i];
        printf("[Worker %lu] %s: kicking out client %d for client %d\n",
               (unsigned long)pthread_self(), fileName, current, client_fd);
        dprintf(current, "KICK %s\n", fileName); // their client saves, closes nano, and sends SAVE

        struct timespec deadline;
        clock_gettime(CLOCK_REALTIME, &deadline);
        deadline.tv_sec += KICK_TIMEOUT;
        int rc = 0;
        while (rc == 0 && open_owner[i] == current && strcmp(open_files[i], fileName) == 0) {
            rc = pthread_cond_timedwait(&file_released, &files_mutex, &deadline); // releases the mutex while asleep
        }
        if (rc != 0 && open_owner[i] == current && strcmp(open_files[i], fileName) == 0) {
            printf("[Worker %lu] %s: client %d never saved, taking the file anyway\n",
                   (unsigned long)pthread_self(), fileName, current);
            break; // i still points at their slot, we take it over below
        }
    }
    if (i < 0) { // nobody has it: grab a free slot
        for (i = 0; i < MAX_OPEN && open_owner[i] != 0; i++);
        if (i == MAX_OPEN) {
            pthread_mutex_unlock(&files_mutex);
            shutdown(client_fd, SHUT_RDWR);
            return;
        }
        snprintf(open_files[i], sizeof(open_files[i]), "%s", fileName);
    }
    open_owner[i] = client_fd;

    // Load the file into memory. If it doesn't exist yet, send it empty and SAVE will create it.
    char path[512];
    size_t fileSize = 0;
    char *contents = NULL;
    snprintf(path, sizeof(path), "%s%s", FILE_DIRECTORY, fileName);
    FILE *file = fopen(path, "rb");
    if (file != NULL) {
        fseek(file, 0, SEEK_END);
        long size = ftell(file);
        rewind(file);
        contents = malloc(size + 1);
        if (contents != NULL) {
            fileSize = fread(contents, 1, size, file);
        }
        fclose(file);
    }

    // Still holding the mutex, so a KICK for this client can't land in the middle of its file
    send(client_fd, &fileSize, sizeof(fileSize), 0);
    if (fileSize > 0) {
        send(client_fd, contents, fileSize, 0);
    }
    pthread_mutex_unlock(&files_mutex);
    free(contents);
}

// SAVE: the client sends "SAVE\n", then the new size as a raw long, then the file's bytes.
// The server already knows which file, because this client OPENed it.
void saveFile(int client_fd) {
    long size;
    if (readExact(client_fd, &size, sizeof(size)) < 0 || size < 0 || size > 10000000) {
        shutdown(client_fd, SHUT_RDWR); // can't tell where the data ends, so drop this client
        return;
    }
    char *contents = malloc(size + 1);
    if (contents == NULL || readExact(client_fd, contents, size) < 0) {
        free(contents);
        shutdown(client_fd, SHUT_RDWR);
        return;
    }

    pthread_mutex_lock(&files_mutex);
    int i;
    for (i = 0; i < MAX_OPEN && open_owner[i] != client_fd; i++);
    if (i == MAX_OPEN) {
        // This client took longer than KICK_TIMEOUT to save after being kicked, so the file was given away
        printf("[Worker %lu] client %d saved too late, save ignored\n", (unsigned long)pthread_self(), client_fd);
        dprintf(client_fd, "REJECTED\n");
    } else {
        char path[512];
        snprintf(path, sizeof(path), "%s%s", FILE_DIRECTORY, open_files[i]);
        FILE *file = fopen(path, "ab");
        if (file != NULL) {
            fwrite(contents, 1, size, file);
            fclose(file);
            dprintf(client_fd, "SAVED\n");
        } else {
            dprintf(client_fd, "ERROR could not write file\n");
        }
        open_owner[i] = 0; // done editing: release the file
        pthread_cond_broadcast(&file_released); // wake whoever kicked us and is waiting for this file
    }
    pthread_mutex_unlock(&files_mutex);
    free(contents);
}

void process_command(char *command, int client_fd) {

    char *argument = strchr(command, ' ');

    if (argument != NULL) {
        *argument = '\0';
        argument++;
    }

    if (strncmp(command, "STATUS", 6) == 0) {
        fileStatus(argument, client_fd);

    } else if (strncmp(command, "OPEN", 4) == 0) {
        openFile(argument, client_fd);

    } else if (strncmp(command, "SAVE", 4) == 0) {
        saveFile(client_fd);

    } else if (strncmp(command, "INFO", 4) == 0) {
        // Handle INFO command
        if (argument == NULL || strlen(argument) == 0) {
            dprintf(client_fd, "Error: No filename provided.\n.END.\n");
            return;
        }

        lastModified(argument, client_fd);
        dprintf(client_fd, ".END.\n");

    } else if (strncmp(command, "LIST", 4) == 0) {
        // Handle LIST command
        listFiles(FILE_DIRECTORY, client_fd); // no .END. here: the client reads the list with a single recv()


    } else if (strncmp(command, "QUIT", 4) == 0) {
        // Handle QUIT command
        dprintf(client_fd, "Quitting server\n.END.\n");
        return; // the client closes its end, and handle_client cleans up
    } else {
        // Handle unknown command
        dprintf(client_fd, "Unknown command: %s\n.END.\n", command);
    }
}