// compressor.cpp
// Simple file compressor / decompressor using Huffman coding.


#include <bits/stdc++.h>
using namespace std;

using u8  = uint8_t;
using u32 = uint32_t;
using u64 = uint64_t;

static const string MAGIC = "HUF1"; // 4 bytes

// Bit-level writer
struct BitWriter {
    FILE* out = nullptr;
    u8 buffer = 0;
    int bits_filled = 0; // number of bits currently in buffer (0..7)

    BitWriter(FILE* out_): out(out_) {}

    void write_bit(int bit) {
        if (bit) buffer |= (1u << (7 - bits_filled));
        bits_filled++;
        if (bits_filled == 8) flush_byte();
    }

    void write_bits(const string &bits) {
        for (char c : bits) write_bit(c == '1');
    }

    void flush_byte() {
        if (!out) return;
        if (bits_filled == 0) return;
        fputc(buffer, out);
        buffer = 0;
        bits_filled = 0;
    }

    // call at the end to pad the last byte with zeros and flush
    void finish() {
        if (bits_filled) {
            // pad remaining bits with zeros
            fputc(buffer, out);
            buffer = 0;
            bits_filled = 0;
        }
        fflush(out);
    }
};

// Bit-level reader
struct BitReader {
    FILE* in = nullptr;
    u8 buffer = 0;
    int bits_left = 0; // bits left in buffer (0..7)

    BitReader(FILE* in_): in(in_) {}

    // returns -1 on EOF
    int read_bit() {
        if (bits_left == 0) {
            int c = fgetc(in);
            if (c == EOF) return -1;
            buffer = (u8)c;
            bits_left = 8;
        }
        int bit = (buffer & (1u << (bits_left - 1))) ? 1 : 0;
        bits_left--;
        return bit;
    }
};

// Huffman tree node
struct Node {
    u64 freq;
    int symbol; // -1 for internal nodes
    Node* left;
    Node* right;
    Node(u64 f, int s=-1, Node* l=nullptr, Node* r=nullptr) : freq(f), symbol(s), left(l), right(r) {}
};

// comparator for priority queue (min-heap)
struct NodeCmp {
    bool operator()(Node* a, Node* b) const {
        if (a->freq != b->freq) return a->freq > b->freq;
        // tie-breaker: prefer lower symbol to stabilize tree
        int sa = a->symbol < 0 ? 256 : a->symbol;
        int sb = b->symbol < 0 ? 256 : b->symbol;
        return sa > sb;
    }
};

void delete_tree(Node* n) {
    if (!n) return;
    delete_tree(n->left);
    delete_tree(n->right);
    delete n;
}

// build Huffman tree from frequency array (size 256)
Node* build_tree(const array<u64,256>& freq) {
    priority_queue<Node*, vector<Node*>, NodeCmp> pq;
    for (int i=0;i<256;i++) {
        if (freq[i] > 0) {
            pq.push(new Node(freq[i], i));
        }
    }
    // edge case: no symbols (empty file)
    if (pq.empty()) return nullptr;
    // edge case: only one distinct symbol -> create a dummy sibling so codes exist
    if (pq.size() == 1) {
        Node* only = pq.top(); pq.pop();
        Node* parent = new Node(only->freq, -1, only, new Node(0, -2)); // -2 placeholder
        return parent;
    }
    while (pq.size() > 1) {
        Node* a = pq.top(); pq.pop();
        Node* b = pq.top(); pq.pop();
        Node* parent = new Node(a->freq + b->freq, -1, a, b);
        pq.push(parent);
    }
    return pq.top();
}

// produce codes (string of '0'/'1') for each byte symbol
void make_codes(Node* root, array<string,256>& codes, string curr="") {
    if (!root) return;
    if (root->symbol >= 0) {
        // leaf
        codes[root->symbol] = (curr.empty() ? string("0") : curr); // if single symbol, give "0"
        return;
    }
    if (root->left)  make_codes(root->left,  codes, curr + '0');
    if (root->right) make_codes(root->right, codes, curr + '1');
}

// helper: write u64 in little-endian
void write_u64(FILE* f, u64 v) {
    for (int i=0;i<8;i++) fputc((v >> (i*8)) & 0xFF, f);
}
u64 read_u64(FILE* f) {
    u64 v = 0;
    for (int i=0;i<8;i++) {
        int c = fgetc(f);
        if (c == EOF) throw runtime_error("Unexpected EOF while reading u64");
        v |= (u64(c) << (i*8));
    }
    return v;
}

// Compress file `inpath` -> `outpath`
void compress_file(const string& inpath, const string& outpath) {
    // read entire input
    ifstream ifs(inpath, ios::binary);
    if (!ifs) { cerr << "Error: cannot open input file '" << inpath << "'\n"; exit(1); }
    vector<u8> data((istreambuf_iterator<char>(ifs)), istreambuf_iterator<char>());
    ifs.close();

    // compute frequencies
    array<u64,256> freq;
    freq.fill(0);
    for (u8 b : data) freq[b]++;

    Node* root = build_tree(freq);

    FILE* out = fopen(outpath.c_str(), "wb");
    if (!out) { cerr << "Error: cannot open output file '" << outpath << "'\n"; delete_tree(root); exit(1); }

    // write header:
    // 4 bytes magic, 8 bytes original_size, then 256 * 8 bytes frequencies (little-endian)
    fwrite(MAGIC.data(), 1, MAGIC.size(), out);
    write_u64(out, (u64)data.size());
    for (int i=0;i<256;i++) write_u64(out, freq[i]);

    // build codes
    array<string,256> codes;
    codes.fill(string());
    if (root) make_codes(root, codes);

    BitWriter bw(out);

    // write encoded bitstream
    for (u8 b : data) {
        bw.write_bits(codes[b]);
    }
    // finish and close
    bw.finish();
    fclose(out);
    delete_tree(root);

    cout << "Compressed '" << inpath << "' -> '" << outpath << "' (" << data.size() << " -> " << "variable" << " bytes)\n";
}

// Decompress file `inpath` -> `outpath`
void decompress_file(const string& inpath, const string& outpath) {
    FILE* in = fopen(inpath.c_str(), "rb");
    if (!in) { cerr << "Error: cannot open input file '" << inpath << "'\n"; exit(1); }

    // read magic
    char magicbuf[5] = {0};
    if (fread(magicbuf, 1, 4, in) != 4) { cerr << "Error: input file too small or corrupt\n"; fclose(in); exit(1); }
    if (string(magicbuf,4) != MAGIC) { cerr << "Error: not a valid HUF1 file\n"; fclose(in); exit(1); }

    u64 original_size = read_u64(in);
    array<u64,256> freq;
    for (int i=0;i<256;i++) freq[i] = read_u64(in);

    Node* root = build_tree(freq);
    if (!root) {
        // empty original file
        ofstream ofs(outpath, ios::binary);
        ofs.close();
        fclose(in);
        cout << "Decompressed empty input to '" << outpath << "'\n";
        return;
    }

    // Inverse traversal: read bits and traverse tree until reach leaf, emit symbol
    BitReader br(in);
    ofstream ofs(outpath, ios::binary);
    if (!ofs) { cerr << "Error: cannot open output file '" << outpath << "'\n"; delete_tree(root); fclose(in); exit(1); }

    u64 written = 0;
    Node* cur;
    // For the special case of single symbol, we need to detect; easier to check if root->left and root->right?
    bool single_symbol = (root->left && root->left->symbol >= 0 && root->right && root->right->symbol == -2) ||
                         (root->left && root->left->symbol == -2 && root->right && root->right->symbol >= 0);
    if (single_symbol) {
        // find the actual symbol
        int sym = -1;
        if (root->left && root->left->symbol >=0) sym = root->left->symbol;
        if (root->right && root->right->symbol >=0) sym = root->right->symbol;
        // write 'original_size' copies of sym
        for (u64 i=0;i<original_size;i++) ofs.put(char(sym));
        ofs.close();
        delete_tree(root);
        fclose(in);
        cout << "Decompressed (single-symbol) to '" << outpath << "'\n";
        return;
    }

    while (written < original_size) {
        cur = root;
        // traverse until leaf
        while (cur->symbol < 0) {
            int bit = br.read_bit();
            if (bit == -1) {
                // premature EOF
                delete_tree(root);
                fclose(in);
                ofs.close();
                cerr << "Error: Unexpected EOF while decoding\n";
                exit(1);
            }
            if (bit == 0) {
                cur = cur->left;
            } else {
                cur = cur->right;
            }
            if (!cur) {
                delete_tree(root);
                fclose(in);
                ofs.close();
                cerr << "Error: Corrupt Huffman stream\n";
                exit(1);
            }
        }
        ofs.put(char(cur->symbol));
        written++;
    }

    ofs.close();
    fclose(in);
    delete_tree(root);
    cout << "Decompressed '" << inpath << "' -> '" << outpath << "' (" << original_size << " bytes)\n";
}

void print_help(const char* prog) {
    cout << "Usage: " << prog << " -c inputfile outputfile    # compress\n"
         << "       " << prog << " -d inputfile outputfile    # decompress\n"
         << "       " << prog << " -h                       # help\n";
}

int main(int argc, char** argv) {
    if (argc < 2) { print_help(argv[0]); return 0; }
    string mode = argv[1];
    try {
        if (mode == "-c") {
            if (argc != 4) { print_help(argv[0]); return 1; }
            string in = argv[2], out = argv[3];
            compress_file(in, out);
        } else if (mode == "-d") {
            if (argc != 4) { print_help(argv[0]); return 1; }
            string in = argv[2], out = argv[3];
            decompress_file(in, out);
        } else {
            print_help(argv[0]);
            return 1;
        }
    } catch (const exception& ex) {
        cerr << "Fatal error: " << ex.what() << "\n";
        return 1;
    }
    return 0;
}
