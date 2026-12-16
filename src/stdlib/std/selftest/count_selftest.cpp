// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "count_selftest.h"

#include "camel/core/mm.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/ref.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/tuple.h"

#include <format>
#include <new>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace camel::core::rtdata {

namespace {

void require(bool condition, std::string_view what) {
    if (!condition) {
        throw std::runtime_error(std::format("count self-test: {}", what));
    }
}

void releaseOne(Object *value) {
    value->dropCount();
    value->release();
}

} // namespace

bool debugRunCountSelfTest() {
    using camel::core::mm::autoSpace;
    using camel::core::type::ArrayType;
    using camel::core::type::TupleType;
    using camel::core::type::Type;

    // A tuple field and an array element are holders of the value they store, and the creator's
    // holder is given up separately. The value is still counted by its container after that.
    {
        TupleType *oneString = TupleType::create(std::vector<Type *>{Type::String()});
        String *text         = String::from("count self-test tuple", autoSpace());
        require(text->count() == 1, "a new string starts with one holder");
        Tuple *tuple = Tuple::create(1, autoSpace());
        require(tuple->count() == 1, "a new tuple starts with one holder");
        tuple->set(0, text, oneString);
        require(text->count() == 2, "a tuple field retains the string it stores");
        text->dropCount();
        require(text->count() == 1, "the creator's holder is gone, the field's remains");
        tuple->dropCount();
        require(text->count() == 1, "the field still holds the string after the tuple's holder");
        tuple->release();
    }
    {
        ArrayType *stringArray = ArrayType::create(Type::String());
        Array *array           = Array::create(autoSpace(), stringArray, 1);
        String *element        = String::from("count self-test array", autoSpace());
        require(element->count() == 1, "a new array element starts with one holder");
        array->set(0, element, stringArray);
        require(element->count() == 2, "an array element retains the string it stores");
        element->dropCount();
        require(element->count() == 1, "the creator's holder is gone, the element's remains");
        array->dropCount();
        require(
            element->count() == 1,
            "the element still holds the string after the array's holder");
        array->release();
    }

    // A Ref box is a counted holder of its content: creating the box retains the content, and
    // clearing the box releases that holder without releasing the box itself.
    {
        String *content = String::from("count self-test ref", autoSpace());
        require(content->count() == 1, "the ref content starts with one holder");
        RefBox *box = RefBox::create(autoSpace(), Type::String(), toSlot(content));
        require(box->count() == 1, "a new Ref box starts with one holder");
        require(content->count() == 2, "the Ref box retains its content");
        box->set(NullSlot);
        require(content->count() == 1, "clearing the Ref box releases its content holder");
        require(box->count() == 1, "clearing the Ref box does not release the box");
        box->dropCount();
        box->release();
        require(content->count() == 1, "releasing the empty box leaves the content");
        releaseOne(content);
    }

    // Three-state count: a value marked shared counts holders as a negative number, and the drop
    // that reaches zero is the one the release mode reads.
    {
        Tuple *shared = Tuple::create(0, autoSpace());
        require(shared->count() == 1, "a tuple before sharing has one holder");
        shared->markSharedCount();
        require(shared->count() == -1, "marking shared turns the one holder negative");
        require(shared->countIsShared(), "the negative count reads as shared");
        shared->retainCount();
        require(shared->count() == -2, "a shared retain adds a holder");
        require(!shared->dropCount(), "dropping one of two handles does not reach zero");
        require(shared->count() == -1, "the shared count is one holder after the first drop");
        require(shared->dropCount(), "dropping the last handle reaches zero");
        require(shared->count() == 0, "the shared count ends at zero");
        shared->release();
    }

    // A long chain is released by the worklist, not by recursion: a million nodes must not use the
    // C++ stack for one link each. Each node is a one-field tuple whose field is a traced type; the
    // field holds the next link, so releasing the root drops the one count per link and the
    // worklist walks the chain. This fixture drives the release walk only, not typed tracing.
    {
        TupleType *linkType     = TupleType::create(std::vector<Type *>{Type::String()});
        constexpr size_t kNodes = 1000000;
        Tuple *root             = Tuple::create(1, autoSpace());
        Tuple *node             = root;
        for (size_t i = 1; i < kNodes; ++i) {
            Tuple *child = Tuple::create(1, autoSpace());
            node->set(0, child, linkType);
            child->dropCount();
            node = child;
        }
        require(root->count() == 1, "the chain's root has one holder");
        root->dropCount();
        root->release();
    }

    return true;
}

} // namespace camel::core::rtdata