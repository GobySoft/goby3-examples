goby_add_app(TARGET goby3_example_trail_contact
  SOURCES contact.cpp
  PROTOS config.proto
  LINK_LIBRARIES goby_zeromq goby3_example_trail_messages)
