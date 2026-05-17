#pragma once

#include <cstdint>
#include <cstdlib>
#include <stdexcept>

struct CircularArray {
   private:
       uint8_t start;
       uint8_t _len;
       uint8_t max_size;

       uint8_t* data;

   public:
       CircularArray(uint8_t size) {
           this->max_size = size;
           this->start = 0;
           this->_len = 0;
           this->data = new uint8_t[size];
       }

       ~CircularArray() {
           delete[] this->data;
       }

       uint8_t len() {
           return this->_len;
       }

       void append(uint8_t value) {
           if (this->_len == this->max_size)
               throw std::length_error("Array has no more space for this");
           this->data[(this->start + this->_len++) % this->max_size] = value;
       }

       uint8_t get_i(uint8_t index) {
           return this->data[(this->start + index) % this->max_size];
       }

       uint8_t pop() {
           uint8_t value = this->get_i(this->_len - 1);

           this->_len--;

           return value;
       }

       uint8_t pop_front() {
           uint8_t value = this->get_i(0);

           this->start++;
           this->start %= this->max_size;
           this->_len--;

           return value;
       }

};
