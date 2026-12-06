A note on DLLs
------------

On Windows the API implementation in the SDK does not transcend DLL boundaries by default. That is, the API consumer in
*lib1.dll* will not work with the same singletons the SDK consumer in *lib2.dll* or the main executable has set.

For the API to work across DLL boundaries SDK consumers have to load a bridge DLL provided with the API.

Using the bridge in CMake
^^^^^^^^^^^^^^^^^^^^^^^^^

CMake users need to link the ``opentelemetry-cpp::api_symbol_bridge`` target along with the SDK.

.. code:: cmake

    target_link_libraries(sdk_consumer PRIVATE opentelemetry-cpp::api_symbol_bridge)

Deployment
^^^^^^^^^^

The bridge DLL has to be deployed alongside the SDK consumer that links to it. The location of the bridge on the filesystem
in relation to SDK or API consumer binaries does not matter as long as the SDK consumer can load the bridge on startup.

Cruicially, the bridge DLL ought not be renamed, the name has to exactly match ``opentelemetry_api_symbol_bridge``, excluding the DLL extension.

Limitations
^^^^^^^^^^^

Compared to the way singletons across binary boundaries work on other platforms, Windows has a requirement
of SDK consumers initializing the providers before any access to them in API consumers in other binaries has been made.
Otherwise API consumers will not see the same singleton that has been initialized by the SDK.

As a consequence of this limitation, it is generally preferable for SDK initialization to run strictly before any API-consuming code is executed.