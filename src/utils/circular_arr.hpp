#pragma once

#include <cstdlib>


template <typename T>
struct CircularArray {
   private:
       size_t start;
       size_t _len;
       size_t max_size;

       T* data;

   public:
       CircularArray(size_t size) {
           this->max_size = size;
           this->start = 0;
           this->_len = 0;
           this->data = new T[size];
       }

       ~CircularArray() {
           delete[] this->data;
       }

       size_t len() const {
           return this->_len;
       }

       void push(T value) {
            size_t write_pos = (this->start + this->_len) % this->max_size;
            this->data[write_pos] = value;

            if (this->_len == this->max_size) {
                this->start += 1;
                this->start %= this->max_size;
            }
            else
                this->_len++;
       }

       T get_i(size_t index) const {
           return this->data[(this->start + index) % this->max_size];
       }

       const T& operator[](size_t index) const {
           return data[(start + index) % max_size];
       }
};
