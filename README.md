# ApexRetail POS Management System

ApexRetail is a custom-built, lightweight Point of Sale (POS) and 
inventory management solution. Unlike traditional systems that rely on 
heavy frameworks, this project is built from the ground up using **native 
C++** for the backend engine, providing high performance with a minimal 
memory footprint.



### Core Features
* **High-Performance C++ Backend:** Operates as a standalone HTTP server 
using custom socket programming.
* **SQLite Integration:** Reliable, relational data storage for inventory 
and SKU management.
* **Real-time Inventory:** Asynchronous data synchronization between the 
database and the dashboard.
* **Cyberpunk UI:** A responsive, high-contrast dark mode interface 
designed for administrative clarity.
* **Atomic Transactions:** Server-side logic for checkout processing and 
stock validation.

### System Architecture
The application follows a clean client-server model:
1. **Frontend:** A browser-based interface handling user interaction.
2. **Communication Layer:** Persistent TCP sockets managing HTTP traffic 
with custom request parsing.
3. **Data Layer:** SQLite3 database maintaining inventory state.

### How to Run
1. **Compile the server:**
   ```bash
   g++ -std=c++17 main.cpp -o apex_app -lsqlite3
