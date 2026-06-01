#include <iostream>
#include <mutex>
#include <string>
#include <map>
#include <thread>
#include <cstddef>

using namespace std;

class Node{
    public:
        Node *next;
        Node *prev;

        Node(){   
            this->next = nullptr;
            this->prev = nullptr;
        }
};

class KeyValueHolder{
    public:
        string key;
        string value;
        Node intrusive_node;
        bool not_empty;

        KeyValueHolder(){
            this->key = "";
            this->value = "";
            this->not_empty = false;
        }

        void print_key_value(){
            cout << "(" << key << ", " << value << ")" << endl;
        }
};

class Shard{
    private:
        Node *lru_node;
        Node *mru_node;
        int cap;
        int size;

        unordered_map<string, Node*> umap;
        mutex mtx;

        KeyValueHolder* accessKeyValue(Node* node) {
            return reinterpret_cast<KeyValueHolder*>(
                reinterpret_cast<char*>(node) - offsetof(KeyValueHolder, intrusive_node)
            );
        }

        void isolate(Node* intrusive_node){
            if(intrusive_node == mru_node){
                mru_node = mru_node->prev;
            }
            if(intrusive_node == lru_node){
                lru_node = lru_node->next;
            }

            intrusive_node->next->prev = intrusive_node->prev;
            intrusive_node->prev->next = intrusive_node->next;

            intrusive_node->prev = nullptr;
            intrusive_node->next = nullptr;
        }

        void setMRU(Node* intrusive_node){
            // Presumably ran AFTER isolate()
            intrusive_node->prev = mru_node;
            intrusive_node->next = mru_node->next;
            
            mru_node->next = intrusive_node;
            mru_node->next->prev = intrusive_node;

            KeyValueHolder* container = accessKeyValue(intrusive_node);

            if(container->not_empty){
                intrusive_node = mru_node;
            }
        }


    public:
        Shard(int cap){
            this->size = 0;
            this->cap = cap;
            
            KeyValueHolder* lru_key_value = new KeyValueHolder();
            this->lru_node = &lru_key_value->intrusive_node;

            KeyValueHolder* mru_key_value = lru_key_value;

            for(int i = 0; i < this->cap - 1; i++){
                KeyValueHolder* next = new KeyValueHolder();
                mru_key_value->intrusive_node.next = &(next->intrusive_node);
                mru_key_value = next;
            }

            mru_key_value->intrusive_node.next = &(lru_key_value->intrusive_node);

            this->lru_node = &(lru_key_value->intrusive_node);
            this->mru_node = lru_node;
        }

        void add(const string& key, const string& value) {
            unique_lock<mutex> lock(mtx);
            KeyValueHolder* mru_key_value = accessKeyValue(mru_node);

            if(mru_key_value->not_empty){
                mru_node = mru_node->next;
                mru_key_value = accessKeyValue(mru_node);
            }
            if(lru_node == mru_node){
                umap.erase(mru_key_value->key);
                lru_node = lru_node->next;
            }

            mru_key_value->key = key;
            mru_key_value->value = value;
            mru_key_value->not_empty = true;
            umap[key] = mru_node;
        }


        void update(const string& key, const string& value){
            unique_lock<mutex> lock(mtx);
            if(umap.find(key) == umap.end()){
                return;
            }

            isolate(umap[key]);
            setMRU(umap[key]);

            KeyValueHolder* mru_key_value = accessKeyValue(mru_node);
            mru_key_value->value = value;
        }

        void find(const string& key){
            unique_lock<mutex> lock(mtx);
            if(umap.find(key) == umap.end()){
                return;
            }

            isolate(umap[key]);
            setMRU(umap[key]);

            KeyValueHolder* mru_key_value = accessKeyValue(mru_node);
            
        }

        void remove(const string& key){
            unique_lock<mutex> lock(mtx);
            if(umap.find(key) == umap.end()){
                return;
            }

            Node* removed_node = umap[key];
            KeyValueHolder* removed_key_value = accessKeyValue(umap[key]);

            removed_key_value->not_empty = false;
            umap.erase(key);
            isolate(removed_node);
            setMRU(removed_node);


            KeyValueHolder* mru_key_value = accessKeyValue(mru_node);
        }

};

class Cache{
private:
    int shard_count;
    vector<Shard*> shard_vect;

    unsigned long djb2_hash(unsigned const char *const str) {
        unsigned long hash = 5381;
        int idx = 0;
        while (const int c = str[idx++]) {
            hash = ((hash << 5) + hash) + c; /* hash * 33 + c */
        }   
        return hash;
    }

    unsigned int key_hash(const string& key){
        unsigned long hash_val = djb2_hash((unsigned char *)key.c_str()) % shard_vect.size();
        return hash_val;
    }


public:
    Cache(int shard_count, int cap){
        this->shard_count = shard_count;
        for(int i = 0; i < shard_count; i++){
            shard_vect.push_back(new Shard(cap/shard_count + 1));
        }
    }

    void add(const string& key, const string& val){
        shard_vect[key_hash(key)]->add(key, val);
    }

    void update(const string& key, const string& val){
        shard_vect[key_hash(key)]->update(key, val);
    }

    void find(const string& key){
        shard_vect[key_hash(key)]->find(key);
    }

    void remove(const string& key){
        shard_vect[key_hash(key)]->remove(key);
    }
};

Cache *lru_cache;

// Test starts
vector<pair<int, unique_ptr<mutex>>> kv_vect;

void thread_loop_helper(const int command_count,
                        const int command_idx, 
                        const int key_idx) {
    const string key = to_string(key_idx);
    unique_lock<mutex> lock(*kv_vect[key_idx].second);
    if (command_idx == 0) {
        const int val_int = rand() % command_count * 10;
        const string val = to_string(val_int);
        lru_cache->add(key, val);
        if (kv_vect[key_idx].first == -1){
            kv_vect[key_idx].first = val_int;
        }
        return;
    }
    if (command_idx == 1) {
        int val_int = rand() % command_count * 10;
        const string val = to_string(val_int);
        lru_cache->update(key, val);
        if (kv_vect[key_idx].first != -1) {
            kv_vect[key_idx].first = val_int;
        }
        return;
    }
    if (command_idx == 2) {
        lru_cache->find(key);
        return;
    }
    if (command_idx == 3) {
        lru_cache->remove(key);
        if (kv_vect[key_idx].first != -1) {
            kv_vect[key_idx].first = -1;
        }
        return;
    }
}

void thread_loop(const int command_count){
    for(int i = 0; i < command_count; i++){
        int key_idx = rand() % (command_count/10);
        const string key = to_string(key_idx);
        int command_idx = rand() % 4;
        thread_loop_helper(command_count, command_idx, key_idx);
    }
}

int main(int argc, char* argv[]) {
    // srand(69);
    srand(time(NULL));

    const int command_count = stoi(argv[1]);
    cout << "Setting up value mutex pairs." << endl;
    for (int i = 0; i < command_count/10; i++) {
        kv_vect.emplace_back(-1, make_unique<mutex>());
    }

    cout << "Value mutex pairs set up." << endl;

    int shard_count = stoi(argv[2]);
    int cap = command_count / 10;

    lru_cache = new Cache(shard_count, cap);

    vector<thread> threads;

    for(int i = 0; i < shard_count; i++){
        threads.push_back(thread(thread_loop, command_count));
    }

    for(int i = 0; i < shard_count; i++){
        threads[i].join();
    }

    return 0;
}